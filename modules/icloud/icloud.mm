#include "icloud.h"
#include "zone_cache.h"

#include "core/config/project_settings.h"
#include "core/io/json.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "modules/purr/apple_bridge.h"

#include <atomic>

#import <CloudKit/CloudKit.h>
#import <Foundation/Foundation.h>
#if defined(MACOS_ENABLED)
#import <Security/Security.h>
#endif

ICloud *ICloud::singleton = nullptr;

void ICloudCall::_bind_methods() {
	ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
}

namespace {

NSString *const RECORD_TYPE = @"PurrFile";
NSString *const ZONE_NAME = @"Purr";
// Set once the zone is known to exist (creating it again is harmless, just slower).
std::atomic_bool zone_ready = false;
std::atomic_uint64_t account_generation = 1;
void clear_sharing();
id account_observer = nil;
CKContainer *container = nil;

NSString *ns_string(const String &p_string) {
	return [NSString stringWithUTF8String:p_string.utf8().get_data()];
}

String godot_string(NSString *p_string) {
	return p_string ? String::utf8(p_string.UTF8String) : String();
}

Dictionary result(NSError *p_error) {
	String code = "failed";
	if ([p_error.domain isEqualToString:CKErrorDomain]) {
		switch (p_error.code) {
			case CKErrorNotAuthenticated: code = "not_signed_in"; break;
			case CKErrorNetworkUnavailable:
			case CKErrorNetworkFailure: code = "offline"; break;
			case CKErrorChangeTokenExpired: code = "token_expired"; break;
			case CKErrorZoneNotFound: code = "zone_not_found"; break;
			case CKErrorUserDeletedZone: code = "zone_deleted"; break;
			case CKErrorUnknownItem: code = "not_found"; break;
			case CKErrorServerRecordChanged: code = "conflict"; break;
			case CKErrorQuotaExceeded: code = "quota_exceeded"; break;
			case CKErrorRequestRateLimited: code = "rate_limited"; break;
			case CKErrorPartialFailure: code = "partial_failure"; break;
			case CKErrorPermissionFailure: code = "permission_denied"; break;
			case CKErrorServiceUnavailable: code = "unavailable"; break;
			case CKErrorOperationCancelled: code = "cancelled"; break;
		}
	}
	Dictionary dictionary = AppleBridge::result(p_error, code);
	NSNumber *retry = p_error.userInfo[CKErrorRetryAfterKey];
	if (retry) {
		dictionary["retry_after"] = retry.doubleValue;
	}
	return dictionary;
}

// Milliseconds since 1970: when the record was last saved, as iCloud's servers saw it.
int64_t modified(CKRecord *p_record) {
	return (int64_t)(p_record.modificationDate.timeIntervalSince1970 * 1000.0);
}

Dictionary parse_metadata(NSString *p_json) {
	const Variant parsed = JSON::parse_string(godot_string(p_json));
	return parsed.get_type() == Variant::DICTIONARY ? Dictionary(parsed) : Dictionary();
}

Dictionary metadata_of(CKRecord *p_record) {
	return parse_metadata(p_record[@"metadata"]);
}

// The iCloud containers the game's entitlements give it. CloudKit ends the process when asked for
// a container the game hasn't been given: a game run from the editor, or exported without them.
// Apple's other platforms can't read their own entitlements; the export plugin checks them there.
bool has_container_entitlement(const String &p_container) {
#if defined(MACOS_ENABLED)
	static bool read = false;
	static PackedStringArray containers;
	if (!read) {
		read = true;
		SecTaskRef task = SecTaskCreateFromSelf(kCFAllocatorDefault);
		if (task != nullptr) {
			CFTypeRef value = SecTaskCopyValueForEntitlement(task, CFSTR("com.apple.developer.icloud-container-identifiers"), nullptr);
			if (value != nullptr && CFGetTypeID(value) == CFArrayGetTypeID()) {
				for (CFIndex i = 0; i < CFArrayGetCount((CFArrayRef)value); i++) {
					CFTypeRef entry = CFArrayGetValueAtIndex((CFArrayRef)value, i);
					if (CFGetTypeID(entry) == CFStringGetTypeID()) {
						containers.push_back(godot_string((__bridge NSString *)entry));
					}
				}
			}
			if (value != nullptr) {
				CFRelease(value);
			}
			CFRelease(task);
		}
	}
	return containers.has(p_container);
#else
	NSArray *permitted = NSBundle.mainBundle.infoDictionary[@"PurrCloudContainers"];
	return [permitted isKindOfClass:NSArray.class] && [permitted containsObject:ns_string(p_container)];
#endif
}

CKDatabase *database() {
	return container.privateCloudDatabase;
}

CKRecordZoneID *zone_id() {
	return [[CKRecordZoneID alloc] initWithZoneName:ZONE_NAME ownerName:CKCurrentUserDefaultName];
}

CKRecordID *record_id(const String &p_name) {
	return [[CKRecordID alloc] initWithRecordName:ns_string(p_name) zoneID:zone_id()];
}

// Runs p_then once Purr's zone exists in the player's private database.
void with_zone(void (^p_then)(NSError *)) {
	if (zone_ready) {
		p_then(nil);
		return;
	}
	const uint64_t generation = account_generation.load();
	CKModifyRecordZonesOperation *operation = [[CKModifyRecordZonesOperation alloc] initWithRecordZonesToSave:@[ [[CKRecordZone alloc] initWithZoneID:zone_id()] ] recordZoneIDsToDelete:nil];
	operation.modifyRecordZonesCompletionBlock = ^(NSArray<CKRecordZone *> *saved, NSArray<CKRecordZoneID *> *deleted, NSError *error) {
		if (!error && generation == account_generation) {
			zone_ready = true;
		}
		p_then(error);
	};
	[database() addOperation:operation];
}

} // namespace

ICloud::ICloud() {
	singleton = this;
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::STRING, "icloud/container", PROPERTY_HINT_PLACEHOLDER_TEXT, "iCloud.com.example.game"), "");
	generation = account_generation.load();
	GLOBAL_DEF_BASIC("icloud/sharing", false);
	GLOBAL_DEF_BASIC("icloud/containers", PackedStringArray());
	if (get_container().is_empty() || !has_container_entitlement(get_container())) {
		return;
	}
	container = [CKContainer containerWithIdentifier:ns_string(get_container())];
	const Callable changed = callable_mp(this, &ICloud::account_changed);
	account_observer = [NSNotificationCenter.defaultCenter addObserverForName:CKAccountChangedNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) {
		++account_generation;
		zone_ready = false;
		changed.call_deferred();
	}];
	status = ACCOUNT_CHECKING;
	refresh_account();
}

ICloud::~ICloud() {
	clear_sharing();
	++account_generation;
	if (account_observer) {
		[NSNotificationCenter.defaultCenter removeObserver:account_observer];
		account_observer = nil;
	}
	container = nil;
	zone_ready = false;
	singleton = nullptr;
}

Ref<ICloudCall> ICloud::begin_call() {
	Ref<ICloudCall> call;
	call.instantiate();
	call->generation = generation;
	call->completion = callable_mp(this, &ICloud::finish_call);
	pending.insert(call);
	return call;
}

void ICloud::finish_call(const Ref<ICloudCall> &p_call, const Dictionary &p_result) {
	if (!pending.erase(p_call)) {
		return;
	}
	if (p_call->generation != account_generation) {
		Dictionary changed;
		changed["ok"] = false;
		changed["error"] = "account_changed";
		changed["message"] = "The iCloud account changed while the operation was in progress.";
		p_call->emit_signal(SNAME("completed"), changed);
		return;
	}
	p_call->emit_signal(SNAME("completed"), p_result);
}

Signal ICloud::fail_now(const String &p_error, const String &p_message) {
	const Ref<ICloudCall> call = begin_call();
	Dictionary failed;
	failed["ok"] = false;
	failed["error"] = p_error;
	failed["message"] = p_message;
	callable_mp(this, &ICloud::finish_call).call_deferred(call, failed);
	return Signal(call.ptr(), SNAME("completed"));
}

String ICloud::get_container() const {
	return String(GLOBAL_GET("icloud/container")).strip_edges();
}

// Older builds named local caches after the iCloud Drive token. Keep that path for
// existing players, but only CloudKit can authorise access to the private database.
static String legacy_key() {
	id token = NSFileManager.defaultManager.ubiquityIdentityToken;
	if (!token) {
		return String();
	}
	NSData *data = [NSKeyedArchiver archivedDataWithRootObject:token requiringSecureCoding:NO error:nil];
	return data ? godot_string([data base64EncodedStringWithOptions:0]).sha256_text() : String();
}

static String cached_digest(NSUserDefaults *p_defaults, NSString *p_name) {
	const String value = godot_string([p_defaults stringForKey:p_name]);
	return value.length() == 64 && value.is_valid_hex_number(false) ? value : String();
}

String ICloud::get_account_key() const {
	return generation == account_generation ? account_key : String();
}

String ICloud::get_user_record_id() const {
	return is_available() ? user_record_id : String();
}

bool ICloud::is_available() const {
	return status == ACCOUNT_AVAILABLE && generation == account_generation;
}

void ICloud::account_changed() {
	if (generation == account_generation) {
		return;
	}
	clear_sharing();
	Ref<ICloudCall> previous = checking;
	checking.unref();
	generation = account_generation.load();
	account_key = String();
	user_record_id = String();
	status = ACCOUNT_CHECKING;
	refresh_account();
	if (previous.is_valid()) {
		finish_call(previous, Dictionary());
	}
	emit_signal(SNAME("account_changed"));
}

Signal ICloud::refresh_account() {
	if (!container) {
		return fail_now("unconfigured", "The game has no entitled iCloud container.");
	}
	if (checking.is_valid()) {
		return Signal(checking.ptr(), SNAME("completed"));
	}
	checking = begin_call();
	const Callable done = callable_mp(this, &ICloud::checked);
	const uint64_t request = generation;
	CKContainer *current = container;
	[current accountStatusWithCompletionHandler:^(CKAccountStatus state, NSError *error) {
		if (!error && state == CKAccountStatusAvailable) {
			[current fetchUserRecordIDWithCompletionHandler:^(CKRecordID *record, NSError *fetch_error) {
				const String user = godot_string(record.recordName);
				done.call_deferred(request, !fetch_error && !user.is_empty() ? ACCOUNT_AVAILABLE : ACCOUNT_UNKNOWN, user, result(fetch_error));
			}];
			return;
		}
		AccountStatus answer = ACCOUNT_UNKNOWN;
		if (!error && state == CKAccountStatusNoAccount) {
			answer = ACCOUNT_SIGNED_OUT;
		} else if (!error && state == CKAccountStatusRestricted) {
			answer = ACCOUNT_RESTRICTED;
		} else if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)) {
			if (state == CKAccountStatusTemporarilyUnavailable) {
				answer = ACCOUNT_TEMPORARILY_UNAVAILABLE;
			}
		}
		done.call_deferred(request, answer, String(), result(error));
	}];
	return Signal(checking.ptr(), SNAME("completed"));
}

void ICloud::checked(uint64_t p_generation, int p_status, const String &p_user, const Dictionary &p_result) {
	if (p_generation != account_generation || checking.is_null()) {
		return;
	}
	Ref<ICloudCall> call = checking;
	checking.unref();
	const AccountStatus previous = status;
	const String previous_user = user_record_id;
	status = AccountStatus(p_status);
	Dictionary answer = p_result.duplicate();
	answer["status"] = status;
	if (status == ACCOUNT_AVAILABLE) {
		user_record_id = p_user;
		// A record can remain available when iCloud Drive is disabled. Remember
		// its cache name separately, scoped to this container and user.
		NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
		const String prefix = "purr.icloud." + get_container().sha256_text() + ".";
		const String user = p_user.sha256_text();
		NSString *mapping = ns_string(prefix + "user." + user);
		account_key = cached_digest(defaults, mapping);
		const String old = legacy_key();
		NSString *owner = ns_string(prefix + "legacy." + old);
		if (account_key.is_empty()) {
			account_key = !old.is_empty() && (![defaults objectForKey:owner] || cached_digest(defaults, owner) == user) ? old : user;
			[defaults setObject:ns_string(account_key) forKey:mapping];
		}
		if (!old.is_empty()) {
			// A token observed under multiple CloudKit identities can no longer
			// select a cache on an offline cold launch.
			bool ambiguous = [defaults objectForKey:owner] && cached_digest(defaults, owner) != user;
			[defaults setObject:ambiguous ? @"ambiguous" : ns_string(user) forKey:owner];
		}
	} else {
		if (status == ACCOUNT_SIGNED_OUT || status == ACCOUNT_RESTRICTED) {
			account_key = String();
			user_record_id = String();
		} else if (account_key.is_empty()) {
			// On an offline cold launch, a recognised Drive identity may select
			// a previously linked local cache. It never enables cloud transfers.
			const String old = legacy_key();
			if (!old.is_empty()) {
				const String prefix = "purr.icloud." + get_container().sha256_text() + ".";
				NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
				const String owner = cached_digest(defaults, ns_string(prefix + "legacy." + old));
				if (!owner.is_empty()) {
					account_key = cached_digest(defaults, ns_string(prefix + "user." + owner));
				}
			}
		}
		answer["ok"] = false;
		if (!answer.has("error")) {
			answer["error"] = status == ACCOUNT_SIGNED_OUT ? "not_signed_in" : status == ACCOUNT_RESTRICTED ? "restricted" : "unavailable";
			answer["message"] = "The iCloud account is unavailable.";
		}
	}
	if (previous_user != user_record_id) {
		if (!previous_user.is_empty()) {
			clear_sharing();
		}
		generation = ++account_generation;
		call->generation = generation;
		zone_ready = false;
	}
	if (previous != status || previous_user != user_record_id) {
		emit_signal(SNAME("account_changed"));
	}
	finish_call(call, answer);
}

Signal ICloud::save_file(const String &p_name, const PackedByteArray &p_data, const Dictionary &p_metadata) {
	if (!is_available()) {
		return fail_now("unavailable", "iCloud isn't available: no container, or the player isn't signed in.");
	}
	// CloudKit uploads an asset from a file, so the data goes to a temporary one first.
	NSURL *file = [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString]];
	NSData *data = AppleBridge::data(p_data);
	if (![data writeToURL:file atomically:YES]) {
		return fail_now("failed", "Couldn't write the file for iCloud.");
	}
	const Ref<ICloudCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	CKRecordID *record = record_id(p_name);
	NSString *metadata = ns_string(JSON::stringify(p_metadata));
	const bool conditional = p_name.begins_with("purr_") && p_metadata.has("purr_base");
	const String expected = p_metadata.get("purr_base", "");
	CKDatabase *target = database();
	const uint64_t identity = generation;
	with_zone(^(NSError *zone_error) {
		if (zone_error) {
			[NSFileManager.defaultManager removeItemAtURL:file error:nil];
			call->finish(result(zone_error));
			return;
		}
		void (^write)(CKRecord *) = ^(CKRecord *saving) {
			if (!saving || identity != account_generation) {
				[NSFileManager.defaultManager removeItemAtURL:file error:nil];
				Dictionary stale;
				stale["ok"] = false;
				stale["error"] = "conflict";
				stale["message"] = "The account or file changed before saving.";
				call->finish(stale);
				return;
			}
			saving[@"data"] = [[CKAsset alloc] initWithFileURL:file];
			saving[@"metadata"] = metadata;
			CKModifyRecordsOperation *operation = [[CKModifyRecordsOperation alloc] initWithRecordsToSave:@[ saving ] recordIDsToDelete:nil];
			// CloudKit checks the change tag again at commit.
			operation.savePolicy = conditional ? CKRecordSaveIfServerRecordUnchanged : CKRecordSaveAllKeys;
			operation.modifyRecordsCompletionBlock = ^(NSArray<CKRecord *> *saved, NSArray<CKRecordID *> *deleted, NSError *error) {
				[NSFileManager.defaultManager removeItemAtURL:file error:nil];
				Dictionary done = result(error);
				done["modified"] = saved.firstObject ? modified(saved.firstObject) : (int64_t)0;
				call->finish(done);
			};
			[target addOperation:operation];
		};
		if (!conditional || expected.is_empty()) {
			write([[CKRecord alloc] initWithRecordType:RECORD_TYPE recordID:record]);
			return;
		}
		// Fetch only the revision and system fields, without downloading the old asset.
		CKFetchRecordsOperation *fetch = [[CKFetchRecordsOperation alloc] initWithRecordIDs:@[ record ]];
		fetch.desiredKeys = @[ @"metadata" ];
		fetch.fetchRecordsCompletionBlock = ^(NSDictionary<CKRecordID *, CKRecord *> *records, NSError *error) {
			CKRecord *current = records[record];
			if (error) {
				[NSFileManager.defaultManager removeItemAtURL:file error:nil];
				call->finish(result(error));
				return;
			}
			write(current && String(metadata_of(current).get("revision", "")) == expected ? current : nil);
		};
		[target addOperation:fetch];
	});
	return completed;
}

Signal ICloud::load_file(const String &p_name) {
	if (!is_available()) {
		return fail_now("unavailable", "iCloud isn't available: no container, or the player isn't signed in.");
	}
	const Ref<ICloudCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	[database() fetchRecordWithID:record_id(p_name)
				completionHandler:^(CKRecord *record, NSError *error) {
					Dictionary done = result(error);
					if (record) {
						CKAsset *asset = record[@"data"];
						NSData *data = asset.fileURL ? [NSData dataWithContentsOfURL:asset.fileURL] : nil;
						PackedByteArray bytes = AppleBridge::bytes(data);
						if (!data || (NSUInteger)bytes.size() != data.length) {
							done["ok"] = false;
							done["error"] = "load_failed";
							done["message"] = "The iCloud asset could not be read.";
						}
						done["data"] = bytes;
						done["modified"] = modified(record);
						done["metadata"] = metadata_of(record);
					}
					call->finish(done);
				}];
	return completed;
}

namespace {

// Only the most recently requested listing can advance the cache. Serialise
// commits so a slow older response cannot replace a newer snapshot.
std::atomic_uint64_t list_request = 0;

void fetch_files(Ref<ICloudCall> p_call, CKDatabase *p_database, NSURL *p_url, uint64_t p_generation, uint64_t p_request, bool p_reset) {
	if (p_generation != account_generation) {
		p_call->finish(Dictionary()); // finish_call reports account_changed.
		return;
	}
	NSDictionary *snapshot = p_reset ? nil : ICloudZoneCache::read(p_url);
	CKServerChangeToken *previous = snapshot ? [NSKeyedUnarchiver unarchivedObjectOfClass:CKServerChangeToken.class fromData:snapshot[@"token"] error:nil] : nil;
	NSMutableDictionary<NSString *, NSDictionary *> *files = previous ? [snapshot[@"files"] mutableCopy] : [NSMutableDictionary dictionary];
	CKFetchRecordZoneChangesConfiguration *configuration = [CKFetchRecordZoneChangesConfiguration new];
	configuration.desiredKeys = @[ @"metadata" ];
	configuration.previousServerChangeToken = previous;
	CKFetchRecordZoneChangesOperation *operation = [[CKFetchRecordZoneChangesOperation alloc] initWithRecordZoneIDs:@[ zone_id() ] configurationsByRecordZoneID:@{ zone_id() : configuration }];
	__block NSError *record_error = nil;
	__block NSError *zone_error = nil;
	__block CKServerChangeToken *next = nil;
	operation.fetchAllChanges = YES;
	void (^received)(CKRecordID *, CKRecord *, NSError *) = ^(CKRecordID *record_id, CKRecord *record, NSError *error) {
		@synchronized(files) {
			if (error) {
				record_error = error;
			} else if (record) {
				files[record_id.recordName] = @{ @"name" : record_id.recordName, @"modified" : @(modified(record)), @"metadata" : record[@"metadata"] ?: @"{}" };
			}
		}
	};
#if defined(MACOS_ENABLED) && __MAC_OS_X_VERSION_MIN_REQUIRED < 120000
	if (@available(macOS 12.0, *)) {
		operation.recordWasChangedBlock = received;
	} else {
		operation.recordChangedBlock = ^(CKRecord *record) {
			received(record.recordID, record, nil);
		};
	}
#else
	operation.recordWasChangedBlock = received;
#endif
	operation.recordWithIDWasDeletedBlock = ^(CKRecordID *record_id, CKRecordType type) {
		@synchronized(files) {
			[files removeObjectForKey:record_id.recordName];
		}
	};
	operation.recordZoneFetchCompletionBlock = ^(CKRecordZoneID *zone, CKServerChangeToken *token, NSData *data, BOOL more, NSError *error) {
		if (error) {
			zone_error = error;
		}
		next = more ? nil : token;
	};
	operation.fetchRecordZoneChangesCompletionBlock = ^(NSError *error) {
		NSError *failure = zone_error ?: record_error ?: error;
		if (previous && [failure.domain isEqualToString:CKErrorDomain] && failure.code == CKErrorChangeTokenExpired) {
			fetch_files(p_call, p_database, p_url, p_generation, p_request, true);
			return;
		}
		if (failure || !next) {
			zone_ready = false;
			Dictionary failed = result(failure);
			if (!failure) {
				failed["ok"] = false;
				failed["error"] = "incomplete";
				failed["message"] = "CloudKit did not return a complete file listing.";
			}
			p_call->finish(failed);
			return;
		}
		NSData *token = [NSKeyedArchiver archivedDataWithRootObject:next requiringSecureCoding:YES error:nil];
		@synchronized(p_database) {
			if (p_generation == account_generation && p_request == list_request) {
				// A failed cache write only costs a larger transfer next time.
				ICloudZoneCache::write(p_url, token, files);
			}
		}
		Dictionary done = result(nil);
		Array entries;
		for (NSDictionary *each in files.allValues) {
			Dictionary file;
			file["name"] = godot_string(each[@"name"]);
			file["modified"] = (int64_t)[each[@"modified"] longLongValue];
			file["metadata"] = parse_metadata(each[@"metadata"]);
			entries.push_back(file);
		}
		done["files"] = entries;
		p_call->finish(done);
	};
	[p_database addOperation:operation];
}

} // namespace

Signal ICloud::list_files() {
	if (!is_available()) {
		return fail_now("unavailable", "iCloud isn't available: no container, or the player isn't signed in.");
	}
	const Ref<ICloudCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	const uint64_t identity = generation;
	const uint64_t request = ++list_request;
	CKDatabase *current = database();
	NSString *name = ns_string("purr-files-" + (get_container() + "/" + user_record_id).sha256_text() + ".plist");
	with_zone(^(NSError *zone_error) {
		if (zone_error) {
			call->finish(result(zone_error));
			return;
		}
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
			NSURL *directory = [NSFileManager.defaultManager URLForDirectory:NSCachesDirectory inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:nil];
			fetch_files(call, current, [directory URLByAppendingPathComponent:name], identity, request, false);
		});
	});
	return completed;
}

Signal ICloud::delete_file(const String &p_name) {
	if (!is_available()) {
		return fail_now("unavailable", "iCloud isn't available: no container, or the player isn't signed in.");
	}
	const Ref<ICloudCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	CKModifyRecordsOperation *operation = [[CKModifyRecordsOperation alloc] initWithRecordsToSave:nil recordIDsToDelete:@[ record_id(p_name) ]];
	operation.modifyRecordsCompletionBlock = ^(NSArray<CKRecord *> *saved, NSArray<CKRecordID *> *deleted, NSError *error) {
		call->finish(result(error));
	};
	[database() addOperation:operation];
	return completed;
}

#include "cloud_records.inc"
#include "cloud_sharing.inc"
#include "cloud_changes.inc"
#include "cloud_mutations.inc"

void ICloud::_bind_methods() {
	bind_records();
	bind_mutations();
	bind_sharing();
	ClassDB::bind_method(D_METHOD("get_account_status"), &ICloud::get_account_status);
	ClassDB::bind_method(D_METHOD("get_user_record_id"), &ICloud::get_user_record_id);
	ClassDB::bind_method(D_METHOD("refresh_account"), &ICloud::refresh_account);
	ADD_SIGNAL(MethodInfo("account_changed"));
	BIND_ENUM_CONSTANT(ACCOUNT_UNCONFIGURED);
	BIND_ENUM_CONSTANT(ACCOUNT_CHECKING);
	BIND_ENUM_CONSTANT(ACCOUNT_AVAILABLE);
	BIND_ENUM_CONSTANT(ACCOUNT_SIGNED_OUT);
	BIND_ENUM_CONSTANT(ACCOUNT_RESTRICTED);
	BIND_ENUM_CONSTANT(ACCOUNT_TEMPORARILY_UNAVAILABLE);
	BIND_ENUM_CONSTANT(ACCOUNT_UNKNOWN);
	ClassDB::bind_method(D_METHOD("get_container"), &ICloud::get_container);
	ClassDB::bind_method(D_METHOD("get_account_key"), &ICloud::get_account_key);
	ClassDB::bind_method(D_METHOD("is_available"), &ICloud::is_available);
	ClassDB::bind_method(D_METHOD("save_file", "name", "data", "metadata"), &ICloud::save_file, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("load_file", "name"), &ICloud::load_file);
	ClassDB::bind_method(D_METHOD("list_files"), &ICloud::list_files);
	ClassDB::bind_method(D_METHOD("delete_file", "name"), &ICloud::delete_file);
}
