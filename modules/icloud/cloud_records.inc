// The general CloudKit API shares the singleton's entitled container, account
// generation, error conversion and main-thread completion with the save API.
#import <CoreLocation/CoreLocation.h>
#include "record_list.h"

namespace {

String alternate_container(const Dictionary &p_options) {
	const String selected = String(p_options.get("container", "")).strip_edges();
	return selected == godot_string(container.containerIdentifier) ? String() : selected;
}

CKContainer *selected_container(const Dictionary &p_options) {
	const String selected = alternate_container(p_options);
	if (p_options.has("container") && p_options["container"].get_type() != Variant::STRING) {
		return nil;
	}
	if (selected.is_empty()) {
		return container;
	}
	// Never pass arbitrary script input to this API. CloudKit can terminate
	// a process that requests a container outside its signed entitlements.
	const PackedStringArray extras = GLOBAL_GET("icloud/containers");
	if (!container || !extras.has(selected) || !has_container_entitlement(selected)) {
		return nil;
	}
	return [CKContainer containerWithIdentifier:ns_string(selected)];
}

CKDatabase *scope_database(ICloud::Database p_scope, const Dictionary &p_options = Dictionary()) {
	CKContainer *selected = selected_container(p_options);
	switch (p_scope) {
		case ICloud::DATABASE_PUBLIC: return selected.publicCloudDatabase;
		case ICloud::DATABASE_PRIVATE: return selected.privateCloudDatabase;
		case ICloud::DATABASE_SHARED: return selected.sharedCloudDatabase;
		default: return nil;
	}
}

Dictionary invalid(const String &p_message) {
	Dictionary answer;
	answer["ok"] = false;
	answer["error"] = "invalid_argument";
	answer["message"] = p_message;
	return answer;
}

bool valid_name(const String &p_name) {
	return !p_name.is_empty() && !p_name.begins_with("_") && p_name.utf8().length() <= 255;
}

bool valid_field(const String &p_name) {
	return valid_name(p_name) && p_name.is_valid_ascii_identifier();
}

CKRecordZoneID *record_zone(ICloud::Database p_scope, const Dictionary &p_options) {
	const String zone = p_options.get("zone", "");
	const String owner = p_options.get("owner", "");
	if (p_scope == ICloud::DATABASE_SHARED) {
		if (owner.is_empty() || zone.is_empty()) {
			return nil;
		}
	} else if (!owner.is_empty()) {
		return nil;
	}
	if (zone.is_empty()) {
		return CKRecordZone.defaultRecordZone.zoneID;
	}
	if (p_scope == ICloud::DATABASE_PUBLIC || !valid_name(zone) || zone == "Purr") {
		return nil;
	}
	return [[CKRecordZoneID alloc] initWithZoneName:ns_string(zone) ownerName:owner.is_empty() ? CKCurrentUserDefaultName : ns_string(owner)];
}

CKRecordID *named_id(CKRecordZoneID *p_zone, const String &p_name) {
	return valid_name(p_name) ? [[CKRecordID alloc] initWithRecordName:ns_string(p_name) zoneID:p_zone] : nil;
}

// Native revisions and cursors never accept archived bytes from the game.
// A handle cannot be replayed after a switch of account, database or zone.
class CloudHandle : public RefCounted {
	GDCLASS(CloudHandle, RefCounted);

protected:
	static void _bind_methods() {}

public:
	id value = nil;
	CKRecordZoneID *zone = nil;
	uint64_t generation = 0;
	String alternate;
	ICloud::Database scope = ICloud::DATABASE_PRIVATE;
};

struct RecordContext {
	ICloud::Database scope;
	CKRecordZoneID *zone;
	uint64_t generation;
	String alternate = String();

	Ref<CloudHandle> handle(id p_value) const {
		Ref<CloudHandle> token;
		token.instantiate();
		token->value = p_value;
		token->scope = scope;
		token->alternate = alternate;
		token->zone = zone;
		token->generation = generation;
		return token;
	}

	id resolve(const Variant &p_token, Class p_type) const {
		if (p_token.get_type() != Variant::OBJECT) {
			return nil;
		}
		const Ref<CloudHandle> token = p_token;
		if (token.is_null() || token->generation != generation || token->scope != scope || token->alternate != alternate || ![token->zone isEqual:zone] || ![token->value isKindOfClass:p_type]) {
			return nil;
		}
		return token->value;
	}

	id encode(const Variant &p_value, NSMutableArray<NSURL *> *p_files, bool p_list = false, bool p_validate = false) const {
		switch (p_value.get_type()) {
			case Variant::STRING: return ns_string(p_value);
			case Variant::BOOL: return @((bool)p_value);
			case Variant::INT: return @((int64_t)p_value);
			case Variant::FLOAT: return Math::is_finite((double)p_value) ? @((double)p_value) : nil;
			case Variant::PACKED_BYTE_ARRAY: return AppleBridge::data(p_value);
			case Variant::ARRAY: {
				if (p_list) {
					return nil;
				}
				const Array values = p_value;
				CloudRecordList list;
				for (const Variant &value : values) {
					id item = encode(value, p_files, true, p_validate);
					if (!list.append(item, value.get_type(), value.get_type() == Variant::DICTIONARY)) {
						return nil;
					}
				}
				return list.values();
			}
			case Variant::DICTIONARY: {
				const Dictionary tag = p_value;
				if (tag.has("date") && tag["date"].is_num() && Math::is_finite(double(tag["date"]))) {
					return [NSDate dateWithTimeIntervalSince1970:double(tag["date"])];
				}
				if (tag.has("reference") && tag["reference"].get_type() == Variant::STRING) {
					CKRecordID *record = named_id(zone, tag["reference"]);
					return record ? [[CKReference alloc] initWithRecordID:record action:bool(tag.get("delete_self", false)) ? CKReferenceActionDeleteSelf : CKReferenceActionNone] : nil;
				}
				if (tag.has("latitude") && tag.has("longitude") && tag["latitude"].is_num() && tag["longitude"].is_num()) {
					double lat = tag["latitude"], lon = tag["longitude"];
					return CLLocationCoordinate2DIsValid(CLLocationCoordinate2DMake(lat, lon)) ? [[CLLocation alloc] initWithLatitude:lat longitude:lon] : nil;
				}
				if ((p_validate || p_files) && tag.has("asset") && tag["asset"].get_type() == Variant::PACKED_BYTE_ARRAY) {
					// Validate queued assets without materialising a temporary file.
					if (p_validate) {
						return NSNull.null;
					}
					NSURL *file = [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString]];
					if ([AppleBridge::data(tag["asset"]) writeToURL:file atomically:YES]) {
						[p_files addObject:file];
						return [[CKAsset alloc] initWithFileURL:file];
					}
				}
				return nil;
			}
			default: return nil;
		}
	}

	bool apply_fields(const Dictionary &p_item, CKRecord *p_record, NSMutableArray<NSURL *> *p_files = nil) const {
		if (p_item.has("parent")) {
			const Variant parent_name = p_item["parent"];
			CKRecordID *parent = parent_name.get_type() == Variant::STRING ? named_id(zone, parent_name) : nil;
			if ((!parent && parent_name.get_type() != Variant::NIL) || [parent.recordName isEqual:ns_string(p_item["name"])]) {
				return false;
			}
			[p_record setParentReferenceFromRecordID:parent];
		}
		const Dictionary fields = p_item["fields"];
		for (const KeyValue<Variant, Variant> &field : fields) {
			if (field.key.get_type() != Variant::STRING || !valid_field(field.key)) {
				return false;
			}
			id encoded = encode(field.value, p_files, false, !p_record);
			if (!encoded && field.value.get_type() != Variant::NIL) {
				return false;
			}
			if (p_record) {
				p_record[ns_string(field.key)] = encoded;
			}
		}
		return true;
	}

	Variant decode(id p_value) const {
		if ([p_value isKindOfClass:NSString.class]) {
			return godot_string(p_value);
		}
		if ([p_value isKindOfClass:NSNumber.class]) {
			if (CFGetTypeID((__bridge CFTypeRef)p_value) == CFBooleanGetTypeID()) {
				return bool([p_value boolValue]);
			}
			if (CFNumberIsFloatType((__bridge CFNumberRef)p_value)) {
				return [p_value doubleValue];
			}
			return (int64_t)[p_value longLongValue];
		}
		if ([p_value isKindOfClass:NSData.class]) {
			return AppleBridge::bytes(p_value);
		}
		if ([p_value isKindOfClass:NSArray.class]) {
			Array list;
			for (id item in p_value) {
				const Variant value = decode(item);
				if (value.get_type() == Variant::NIL) {
					return Variant();
				}
				list.push_back(value);
			}
			return list;
		}
		Dictionary tag;
		if ([p_value isKindOfClass:NSDate.class]) {
			tag["date"] = [p_value timeIntervalSince1970];
		} else if ([p_value isKindOfClass:CKReference.class]) {
			CKReference *reference = p_value;
			tag["reference"] = godot_string(reference.recordID.recordName);
			tag["delete_self"] = reference.referenceAction == CKReferenceActionDeleteSelf;
		} else if ([p_value isKindOfClass:CLLocation.class]) {
			CLLocation *location = p_value;
			tag["latitude"] = location.coordinate.latitude;
			tag["longitude"] = location.coordinate.longitude;
		} else if ([p_value isKindOfClass:CKAsset.class]) {
			CKAsset *asset = p_value;
			NSData *data = asset.fileURL ? [NSData dataWithContentsOfURL:asset.fileURL] : nil;
			if (!data) {
				return Variant();
			}
			tag["asset"] = AppleBridge::bytes(data);
		} else {
			return Variant();
		}
		return tag;
	}

	Dictionary unpack(CKRecord *p_record) const {
		if ([p_record isKindOfClass:CKShare.class] || ![p_record.recordID.zoneID isEqual:zone]) {
			return Dictionary();
		}
		Dictionary info;
		info["name"] = godot_string(p_record.recordID.recordName);
		info["type"] = godot_string(p_record.recordType);
		info["change_tag"] = godot_string(p_record.recordChangeTag);
		info["creator"] = godot_string(p_record.creatorUserRecordID.recordName);
		info["modified"] = modified(p_record);
		info["created"] = (int64_t)(p_record.creationDate.timeIntervalSince1970 * 1000.0);
		info["revision"] = handle(p_record);
		if (p_record.share) {
			info["share_name"] = godot_string(p_record.share.recordID.recordName);
		}
		if (p_record.parent) {
			info["parent"] = godot_string(p_record.parent.recordID.recordName);
		}
		Dictionary fields;
		for (NSString *key in p_record.allKeys) {
			const Variant value = decode(p_record[key]);
			if (value.get_type() == Variant::NIL) {
				return Dictionary();
			}
			fields[godot_string(key)] = value;
		}
		info["fields"] = fields;
		return info;
	}

	Dictionary report(NSError *p_error) const {
		Dictionary answer = result(p_error);
		if (p_error) {
			NSDictionary *partial = p_error.userInfo[CKPartialErrorsByItemIDKey];
			Dictionary errors;
			for (CKRecordID *record in partial) {
				if ([record isKindOfClass:CKRecordID.class]) {
					errors[godot_string(record.recordName)] = report(partial[record]);
				}
			}
			if (!errors.is_empty()) {
				answer["errors"] = errors;
			}
			if (p_error.userInfo[CKRecordChangedErrorServerRecordKey]) {
				answer["server_record"] = unpack(p_error.userInfo[CKRecordChangedErrorServerRecordKey]);
			}
			if (p_error.userInfo[CKRecordChangedErrorClientRecordKey]) {
				answer["client_record"] = unpack(p_error.userInfo[CKRecordChangedErrorClientRecordKey]);
			}
		}
		return answer;
	}

	Dictionary records(NSArray<CKRecord *> *p_records, NSError *p_error) const {
		Dictionary answer = report(p_error);
		Array entries;
		for (CKRecord *record in p_records) {
			const Dictionary entry = unpack(record);
			if (entry.is_empty()) {
				answer["ok"] = false;
				answer["error"] = "decode_failed";
				answer["message"] = "A CloudKit field or asset could not be read.";
			} else {
				entries.push_back(entry);
			}
		}
		answer["records"] = entries;
		return answer;
	}
};

NSArray<NSString *> *selected_fields(const Dictionary &p_options) {
	PackedStringArray keys = p_options.get("fields", PackedStringArray());
	NSMutableArray *fields = [NSMutableArray array];
	for (const String &key : keys) {
		if (!valid_field(key)) {
			return nil;
		}
		[fields addObject:ns_string(key)];
	}
	return fields;
}

// Format strings and field names come from a fixed grammar. Values are arguments.
NSPredicate *predicate(const RecordContext &p_context, const Dictionary &p_options) {
	if (p_options.has("filters") && p_options["filters"].get_type() != Variant::ARRAY) {
		return nil;
	}
	Array filters = p_options.get("filters", Array());
	NSMutableArray *parts = [NSMutableArray array];
	for (const Variant &value : filters) {
		if (value.get_type() != Variant::ARRAY) {
			return nil;
		}
		Array term = value;
		if (term.size() != 3 || !valid_field(term[0])) {
			return nil;
		}
		id operand = p_context.encode(term[2], nil);
		const String op = term[1];
		NSDictionary *formats = @{ @"==" : @"%K == %@", @"!=" : @"%K != %@", @"<" : @"%K < %@", @"<=" : @"%K <= %@", @">" : @"%K > %@", @">=" : @"%K >= %@", @"begins_with" : @"%K BEGINSWITH %@", @"in" : @"%K IN %@" };
		NSString *format = formats[ns_string(op)];
		if (!format || !operand || (op == "in") != [operand isKindOfClass:NSArray.class] || (op == "begins_with" && ![operand isKindOfClass:NSString.class])) {
			return nil;
		}
		[parts addObject:[NSPredicate predicateWithFormat:format, ns_string(term[0]), operand]];
	}
	return parts.count ? [NSCompoundPredicate andPredicateWithSubpredicates:parts] : [NSPredicate predicateWithValue:YES];
}

NSMapTable<NSNumber *, CKOperation *> *operations() {
	static NSMapTable *items = [NSMapTable strongToWeakObjectsMapTable];
	return items;
}

Signal submit(Ref<ICloudCall> p_call, CKDatabase *p_db, CKDatabaseOperation *p_operation) {
	NSNumber *key = @((uint64_t)p_call->get_instance_id());
	@synchronized(operations()) {
		[operations() setObject:p_operation forKey:key];
	}
	p_operation.completionBlock = ^{
		@synchronized(operations()) {
			[operations() removeObjectForKey:key];
		}
	};
	[p_db addOperation:p_operation];
	return Signal(p_call.ptr(), SNAME("completed"));
}

} // namespace

bool ICloud::cancel_operation(const Signal &p_operation) {
	@synchronized(operations()) {
		CKOperation *operation = [operations() objectForKey:@((uint64_t)p_operation.get_object_id())];
		if (!operation || operation.finished || operation.cancelled) {
			return false;
		}
		[operation cancel];
		return true;
	}
}

Signal ICloud::fetch_records(Database p_scope, const Array &p_ids, const Dictionary &p_options) {
	CKDatabase *db = scope_database(p_scope, p_options);
	if (!db || (p_scope != DATABASE_PUBLIC && !is_available())) {
		return fail_now("unavailable", "A configured database and, for private or shared records, an available account are required.");
	}
	RecordContext context{ p_scope, record_zone(p_scope, p_options), generation, alternate_container(p_options) };
	NSArray *fields = selected_fields(p_options);
	if (!context.zone || p_ids.is_empty() || !fields) {
		return fail_now("invalid_argument", "Check the record names, zone and selected fields.");
	}
	NSMutableArray *ids = [NSMutableArray array];
	for (const Variant &name : p_ids) {
		CKRecordID *record = name.get_type() == Variant::STRING ? named_id(context.zone, name) : nil;
		if (!record || [ids containsObject:record]) {
			return fail_now("invalid_argument", "Each record needs a distinct name.");
		}
		[ids addObject:record];
	}
	Ref<ICloudCall> call = begin_call();
	CKFetchRecordsOperation *fetch = [[CKFetchRecordsOperation alloc] initWithRecordIDs:ids];
	fetch.desiredKeys = p_options.has("fields") ? fields : nil;
	fetch.fetchRecordsCompletionBlock = ^(NSDictionary *records, NSError *error) {
		call->finish(context.records(records.allValues, error));
	};
	return submit(call, db, fetch);
}

Signal ICloud::query_records(Database p_scope, const String &p_type, const Dictionary &p_options) {
	CKDatabase *db = scope_database(p_scope, p_options);
	if (!db || (p_scope != DATABASE_PUBLIC && !is_available())) {
		return fail_now("unavailable", "CloudKit cannot query this database.");
	}
	RecordContext context{ p_scope, record_zone(p_scope, p_options), generation, alternate_container(p_options) };
	NSArray *fields = selected_fields(p_options);
	const int64_t limit = p_options.get("limit", 100);
	if (!context.zone || !valid_field(p_type) || !fields || limit <= 0) {
		return fail_now("invalid_argument", "Check the zone, record type, fields and positive result limit.");
	}
	CKQueryOperation *operation = nil;
	if (p_options.has("cursor")) {
		CKQueryCursor *cursor = context.resolve(p_options["cursor"], CKQueryCursor.class);
		if (!cursor) {
			return fail_now("invalid_argument", "The query cursor is invalid for this database or account.");
		}
		operation = [[CKQueryOperation alloc] initWithCursor:cursor];
	} else {
		NSPredicate *filter = predicate(context, p_options);
		if (!filter) {
			return fail_now("invalid_argument", "Invalid CloudKit filter.");
		}
		CKQuery *query = [[CKQuery alloc] initWithRecordType:ns_string(p_type) predicate:filter];
		PackedStringArray order = p_options.get("sort", PackedStringArray());
		NSMutableArray *descriptors = [NSMutableArray array];
		for (const String &key : order) {
			const String field = key.trim_prefix("-");
			if (!valid_field(field)) {
				return fail_now("invalid_argument", "Invalid CloudKit sort field.");
			}
			[descriptors addObject:[NSSortDescriptor sortDescriptorWithKey:ns_string(field) ascending:field == key]];
		}
		query.sortDescriptors = descriptors;
		operation = [[CKQueryOperation alloc] initWithQuery:query];
		operation.zoneID = context.zone;
	}
	operation.resultsLimit = limit;
	operation.desiredKeys = p_options.has("fields") ? fields : nil;
	NSMutableArray *records = [NSMutableArray array];
	NSMutableDictionary *errors = [NSMutableDictionary dictionary];
	void (^matched)(CKRecordID *, CKRecord *, NSError *) = ^(CKRecordID *record_id, CKRecord *record, NSError *error) {
		if (error) {
			errors[record_id] = error;
		} else if (record) {
			[records addObject:record];
		}
	};
#if defined(MACOS_ENABLED) && __MAC_OS_X_VERSION_MIN_REQUIRED < 120000
	if (@available(macOS 12.0, *)) {
		operation.recordMatchedBlock = matched;
	} else {
		operation.recordFetchedBlock = ^(CKRecord *record) { matched(record.recordID, record, nil); };
	}
#else
	operation.recordMatchedBlock = matched;
#endif
	Ref<ICloudCall> call = begin_call();
	operation.queryCompletionBlock = ^(CKQueryCursor *cursor, NSError *error) {
		if (!error && errors.count) {
			error = [NSError errorWithDomain:CKErrorDomain code:CKErrorPartialFailure userInfo:@{ CKPartialErrorsByItemIDKey : errors }];
		}
		Dictionary answer = context.records(records, error);
		if (cursor) {
			answer["cursor"] = context.handle(cursor);
		}
		call->finish(answer);
	};
	return submit(call, db, operation);
}

Signal ICloud::modify_records(Database p_scope, const Array &p_records, const Array &p_deleted, const Dictionary &p_options) {
	CKDatabase *db = scope_database(p_scope, p_options);
	if (!db || !is_available()) {
		return fail_now("unavailable", "Saving records requires a confirmed iCloud account.");
	}
	RecordContext context{ p_scope, record_zone(p_scope, p_options), generation, alternate_container(p_options) };
	const int policy = p_options.get("policy", SAVE_IF_UNCHANGED);
	const bool atomic = p_options.get("atomic", false);
	if (!context.zone || (p_records.is_empty() && p_deleted.is_empty()) || policy < SAVE_IF_UNCHANGED || policy > SAVE_ALL_FIELDS) {
		return fail_now("invalid_argument", "Check the database, zone, changes and save policy.");
	}
	if (atomic && [context.zone isEqual:CKRecordZone.defaultRecordZone.zoneID]) {
		return fail_now("unsupported", "Atomic changes require a custom zone.");
	}
	Ref<ICloudCall> call = begin_call();
	const Array input = p_records.duplicate(true);
	const Array removed = p_deleted.duplicate();
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
		NSMutableArray *files = [NSMutableArray array];
		NSMutableArray *records = [NSMutableArray array];
		NSMutableArray *deleted = [NSMutableArray array];
		NSMutableSet *seen = [NSMutableSet set];
		void (^cleanup)() = ^{
			for (NSURL *file in files) {
				[NSFileManager.defaultManager removeItemAtURL:file error:nil];
			}
		};
		void (^reject)(const String &) = ^(const String &reason) {
			cleanup();
			call->finish(invalid(reason));
		};
		for (const Variant &name : removed) {
			CKRecordID *record = name.get_type() == Variant::STRING ? named_id(context.zone, name) : nil;
			if (!record || [seen containsObject:record]) {
				reject("Deletes require distinct record names.");
				return;
			}
			[seen addObject:record];
			[deleted addObject:record];
		}
		for (const Variant &value : input) {
			if (value.get_type() != Variant::DICTIONARY) {
				reject("Expected a record dictionary.");
				return;
			}
			Dictionary item = value;
			const String type = item.get("type", "");
			CKRecordID *record_id = named_id(context.zone, item.get("name", ""));
			if (!record_id || !valid_field(type) || [seen containsObject:record_id] || item.get("fields", Variant()).get_type() != Variant::DICTIONARY) {
				reject("Each record needs a distinct name, valid type and fields dictionary.");
				return;
			}
			[seen addObject:record_id];
			CKRecord *record = nil;
			if (item.has("revision")) {
				record = [context.resolve(item["revision"], CKRecord.class) copy];
				if (!record || [record isKindOfClass:CKShare.class] || ![record.recordID isEqual:record_id] || ![record.recordType isEqual:ns_string(type)]) {
					reject("The revision belongs to a different record or account.");
					return;
				}
			} else {
				record = [[CKRecord alloc] initWithRecordType:ns_string(type) recordID:record_id];
			}
			if (!context.apply_fields(item, record, files)) {
				reject("Invalid parent, field name, value or unreadable asset.");
				return;
			}
			[records addObject:record];
		}
		if (context.generation != account_generation) {
			reject("The account changed.");
			return;
		}
		CKModifyRecordsOperation *operation = [[CKModifyRecordsOperation alloc] initWithRecordsToSave:records recordIDsToDelete:deleted];
		operation.atomic = atomic;
		operation.savePolicy = policy == SAVE_IF_UNCHANGED ? CKRecordSaveIfServerRecordUnchanged : policy == SAVE_CHANGED_FIELDS ? CKRecordSaveChangedKeys : CKRecordSaveAllKeys;
		operation.modifyRecordsCompletionBlock = ^(NSArray *saved, NSArray *deleted_ids, NSError *error) {
			Dictionary answer = context.records(saved, error);
			PackedStringArray names;
			for (CKRecordID *record_id in deleted_ids) {
				names.push_back(godot_string(record_id.recordName));
			}
			answer["deleted"] = names;
			cleanup();
			call->finish(answer);
		};
		submit(call, db, operation);
	});
	return Signal(call.ptr(), SNAME("completed"));
}

Signal ICloud::list_zones(Database p_scope, const Dictionary &p_options) {
	CKDatabase *db = scope_database(p_scope, p_options);
	if (p_scope == DATABASE_PUBLIC) {
		return fail_now("unsupported", "The public database only has a default zone.");
	}
	if (!db || !is_available()) {
		return fail_now("unavailable", "Listing zones requires a confirmed iCloud account.");
	}
	Ref<ICloudCall> call = begin_call();
	CKFetchRecordZonesOperation *operation = [CKFetchRecordZonesOperation fetchAllRecordZonesOperation];
	operation.fetchRecordZonesCompletionBlock = ^(NSDictionary *zones, NSError *error) {
		Dictionary answer = result(error);
		Array entries;
		for (CKRecordZone *zone in zones.allValues) {
			if ([zone.zoneID.zoneName isEqual:ZONE_NAME] || [zone.zoneID isEqual:CKRecordZone.defaultRecordZone.zoneID]) {
				continue;
			}
			Dictionary info;
			info["zone"] = godot_string(zone.zoneID.zoneName);
			if (p_scope == DATABASE_SHARED) {
				info["owner"] = godot_string(zone.zoneID.ownerName);
			}
			info["atomic"] = bool(zone.capabilities & CKRecordZoneCapabilityAtomic);
			info["sharing"] = bool(zone.capabilities & CKRecordZoneCapabilitySharing);
			entries.push_back(info);
		}
		answer["zones"] = entries;
		call->finish(answer);
	};
	return submit(call, db, operation);
}

Signal ICloud::modify_zones(const PackedStringArray &p_create, const PackedStringArray &p_delete, const Dictionary &p_options) {
	CKDatabase *db = scope_database(DATABASE_PRIVATE, p_options);
	if (!db || !is_available()) {
		return fail_now("unavailable", "Changing zones requires a confirmed iCloud account.");
	}
	if (p_create.is_empty() && p_delete.is_empty()) {
		return fail_now("invalid_argument", "Specify a zone to create or delete.");
	}
	NSMutableArray *create = [NSMutableArray array];
	NSMutableArray *remove = [NSMutableArray array];
	NSMutableSet *seen = [NSMutableSet set];
	for (int i = 0; i < p_create.size() + p_delete.size(); i++) {
		bool adding = i < p_create.size();
		String name = adding ? p_create[i] : p_delete[i - p_create.size()];
		if (!valid_name(name) || name == "Purr" || [seen containsObject:ns_string(name)]) {
			return fail_now("invalid_argument", "Zone names must be distinct. Purr and the default zone are reserved.");
		}
		[seen addObject:ns_string(name)];
		CKRecordZone *zone = [[CKRecordZone alloc] initWithZoneName:ns_string(name)];
		if (adding) {
			[create addObject:zone];
		} else {
			[remove addObject:zone.zoneID];
		}
	}
	Ref<ICloudCall> call = begin_call();
	CKModifyRecordZonesOperation *operation = [[CKModifyRecordZonesOperation alloc] initWithRecordZonesToSave:create recordZoneIDsToDelete:remove];
	operation.modifyRecordZonesCompletionBlock = ^(NSArray *saved, NSArray *deleted, NSError *error) {
		Dictionary answer = result(error);
		PackedStringArray created_names;
		PackedStringArray deleted_names;
		for (CKRecordZone *zone in saved) {
			created_names.push_back(godot_string(zone.zoneID.zoneName));
		}
		for (CKRecordZoneID *zone in deleted) {
			deleted_names.push_back(godot_string(zone.zoneName));
		}
		answer["created"] = created_names;
		answer["deleted"] = deleted_names;
		call->finish(answer);
	};
	return submit(call, db, operation);
}

Dictionary ICloud::parse_notification(const Dictionary &p_payload) const {
	// Treat notifications as invalidation hints. Never apply fields or change
	// ownership from a payload, which may be pruned, duplicated or outdated.
	if (p_payload.get("ck", Variant()).get_type() != Variant::DICTIONARY) {
		return invalid("Expected a CloudKit remote notification.");
	}
	NSData *data = [ns_string(JSON::stringify(p_payload)) dataUsingEncoding:NSUTF8StringEncoding];
	NSDictionary *payload = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
	CKNotification *notice = payload ? [CKNotification notificationFromRemoteNotificationDictionary:payload] : nil;
	if (!notice || !notice.containerIdentifier.length || !notice.subscriptionID.length) {
		return invalid("CloudKit could not identify this subscription notification.");
	}
	Dictionary options;
	options["container"] = godot_string(notice.containerIdentifier);
	if (!selected_container(options)) {
		Dictionary error = invalid("Notification belongs to an unconfigured container.");
		error["error"] = "unconfigured";
		return error;
	}
	if ([notice.containerIdentifier isEqual:container.containerIdentifier] && notice.subscriptionOwnerUserRecordID && ![notice.subscriptionOwnerUserRecordID.recordName isEqual:ns_string(get_user_record_id())]) {
		Dictionary error = invalid("Notification belongs to a different or not yet identified iCloud account.");
		error["error"] = "account_changed";
		return error;
	}
	CKDatabaseScope scope;
	CKRecordZoneID *zone = nil;
	Dictionary answer = result(nil);
	answer["container"] = options["container"];
	answer["subscription"] = godot_string(notice.subscriptionID);
	answer["pruned"] = bool(notice.isPruned);
	if ([notice isKindOfClass:CKQueryNotification.class]) {
		CKQueryNotification *query = (CKQueryNotification *)notice;
		scope = query.databaseScope;
		zone = query.recordID.zoneID;
		answer["name"] = godot_string(query.recordID.recordName);
		switch (query.queryNotificationReason) {
			case CKQueryNotificationReasonRecordCreated: answer["event"] = "created"; break;
			case CKQueryNotificationReasonRecordUpdated: answer["event"] = "updated"; break;
			case CKQueryNotificationReasonRecordDeleted: answer["event"] = "deleted"; break;
			default: answer["event"] = "query"; break;
		}
	} else if ([notice isKindOfClass:CKRecordZoneNotification.class]) {
		CKRecordZoneNotification *change = (CKRecordZoneNotification *)notice;
		scope = change.databaseScope;
		zone = change.recordZoneID;
		answer["event"] = "zone";
	} else if ([notice isKindOfClass:CKDatabaseNotification.class]) {
		scope = ((CKDatabaseNotification *)notice).databaseScope;
		answer["event"] = "database";
	} else {
		return invalid("Unknown CloudKit subscription notification.");
	}
	switch (scope) {
		case CKDatabaseScopePublic: answer["database"] = DATABASE_PUBLIC; break;
		case CKDatabaseScopePrivate: answer["database"] = DATABASE_PRIVATE; break;
		case CKDatabaseScopeShared: answer["database"] = DATABASE_SHARED; break;
		default: return invalid("Unknown CloudKit database.");
	}
	if (zone && ![zone isEqual:CKRecordZone.defaultRecordZone.zoneID]) {
		answer["zone"] = godot_string(zone.zoneName);
		if (scope == CKDatabaseScopeShared) {
			answer["owner"] = godot_string(zone.ownerName);
		}
	}
	return answer;
}

Signal ICloud::list_subscriptions(Database p_scope, const Dictionary &p_options) {
	CKDatabase *db = scope_database(p_scope, p_options);
	if (!db || !is_available()) {
		return fail_now("unavailable", "Listing subscriptions requires a confirmed iCloud account.");
	}
	Ref<ICloudCall> call = begin_call();
	CKFetchSubscriptionsOperation *operation = [CKFetchSubscriptionsOperation fetchAllSubscriptionsOperation];
	operation.fetchSubscriptionCompletionBlock = ^(NSDictionary *subscriptions, NSError *error) {
		Dictionary answer = result(error);
		PackedStringArray ids;
		Dictionary details;
		for (NSString *key in subscriptions) {
			CKSubscription *subscription = subscriptions[key];
			Dictionary info;
			if ([subscription isKindOfClass:CKQuerySubscription.class]) {
				CKQuerySubscription *query = (CKQuerySubscription *)subscription;
				info["type"] = godot_string(query.recordType);
				info["creation"] = bool(query.querySubscriptionOptions & CKQuerySubscriptionOptionsFiresOnRecordCreation);
				info["update"] = bool(query.querySubscriptionOptions & CKQuerySubscriptionOptionsFiresOnRecordUpdate);
				info["deletion"] = bool(query.querySubscriptionOptions & CKQuerySubscriptionOptionsFiresOnRecordDeletion);
			} else if ([subscription isKindOfClass:CKRecordZoneSubscription.class]) {
				info["zone"] = godot_string(((CKRecordZoneSubscription *)subscription).zoneID.zoneName);
			}
			ids.push_back(godot_string(key));
			details[godot_string(key)] = info;
		}
		answer["subscriptions"] = ids;
		answer["details"] = details;
		call->finish(answer);
	};
	return submit(call, db, operation);
}

Signal ICloud::subscribe(Database p_scope, const String &p_id, const Dictionary &p_options) {
	CKDatabase *db = scope_database(p_scope, p_options);
	if (!db || !is_available()) {
		return fail_now("unavailable", "Subscribing requires a confirmed iCloud account.");
	}
	if (!valid_name(p_id)) {
		return fail_now("invalid_argument", "A subscription needs a valid identifier.");
	}
	NSString *key = ns_string(p_id);
	CKSubscription *subscription = nil;
	if (p_options.has("type")) {
		if (p_scope == DATABASE_SHARED || p_options.has("zone")) {
			return fail_now("unsupported", "Query subscriptions target a private or public record type.");
		}
		const String type = p_options["type"];
		RecordContext context{ p_scope, record_zone(p_scope, p_options), generation, alternate_container(p_options) };
		NSPredicate *filter = predicate(context, p_options);
		if (!valid_field(type) || !filter) {
			return fail_now("invalid_argument", "Check the subscription type and filters.");
		}
		CKQuerySubscriptionOptions events = CKQuerySubscriptionOptions(0);
		if (bool(p_options.get("creation", true))) {
			events |= CKQuerySubscriptionOptionsFiresOnRecordCreation;
		}
		if (bool(p_options.get("update", true))) {
			events |= CKQuerySubscriptionOptionsFiresOnRecordUpdate;
		}
		if (bool(p_options.get("deletion", true))) {
			events |= CKQuerySubscriptionOptionsFiresOnRecordDeletion;
		}
		if (!events) {
			return fail_now("invalid_argument", "Subscribe to at least one record event.");
		}
		subscription = [[CKQuerySubscription alloc] initWithRecordType:ns_string(type) predicate:filter subscriptionID:key options:events];
	} else if (p_options.has("zone")) {
		CKRecordZoneID *zone = record_zone(p_scope, p_options);
		if (p_scope != DATABASE_PRIVATE || !zone || [zone isEqual:CKRecordZone.defaultRecordZone.zoneID]) {
			return fail_now("unsupported", "Zone subscriptions require a custom private zone.");
		}
		subscription = [[CKRecordZoneSubscription alloc] initWithZoneID:zone subscriptionID:key];
	} else if (p_scope != DATABASE_PUBLIC) {
		subscription = [[CKDatabaseSubscription alloc] initWithSubscriptionID:key];
	} else {
		return fail_now("unsupported", "Public subscriptions require a query.");
	}
	CKNotificationInfo *info = [CKNotificationInfo new];
	info.shouldSendContentAvailable = YES;
	subscription.notificationInfo = info;
	Ref<ICloudCall> call = begin_call();
	CKModifySubscriptionsOperation *operation = [[CKModifySubscriptionsOperation alloc] initWithSubscriptionsToSave:@[ subscription ] subscriptionIDsToDelete:nil];
	operation.modifySubscriptionsCompletionBlock = ^(NSArray *saved, NSArray *deleted, NSError *error) {
		call->finish(result(error));
	};
	return submit(call, db, operation);
}

Signal ICloud::unsubscribe(Database p_scope, const String &p_id, const Dictionary &p_options) {
	CKDatabase *db = scope_database(p_scope, p_options);
	if (!db || !is_available()) {
		return fail_now("unavailable", "Unsubscribing requires a confirmed iCloud account.");
	}
	if (!valid_name(p_id)) {
		return fail_now("invalid_argument", "A subscription needs a valid identifier.");
	}
	Ref<ICloudCall> call = begin_call();
	CKModifySubscriptionsOperation *operation = [[CKModifySubscriptionsOperation alloc] initWithSubscriptionsToSave:nil subscriptionIDsToDelete:@[ ns_string(p_id) ]];
	operation.modifySubscriptionsCompletionBlock = ^(NSArray *saved, NSArray *deleted, NSError *error) {
		call->finish(result(error));
	};
	return submit(call, db, operation);
}

void register_cloud_handle() {
	GDREGISTER_INTERNAL_CLASS(CloudHandle);
}

void ICloud::bind_records() {
	BIND_ENUM_CONSTANT(DATABASE_PRIVATE);
	BIND_ENUM_CONSTANT(DATABASE_PUBLIC);
	BIND_ENUM_CONSTANT(DATABASE_SHARED);
	BIND_ENUM_CONSTANT(SAVE_IF_UNCHANGED);
	BIND_ENUM_CONSTANT(SAVE_CHANGED_FIELDS);
	BIND_ENUM_CONSTANT(SAVE_ALL_FIELDS);
	ClassDB::bind_method(D_METHOD("fetch_database_changes", "database", "options"), &ICloud::fetch_database_changes, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("fetch_zone_changes", "database", "options"), &ICloud::fetch_zone_changes);
	ClassDB::bind_method(D_METHOD("fetch_container_user", "container"), &ICloud::fetch_container_user);
	ClassDB::bind_method(D_METHOD("fetch_records", "database", "names", "options"), &ICloud::fetch_records, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("modify_records", "database", "records", "deleted", "options"), &ICloud::modify_records, DEFVAL(Array()), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("query_records", "database", "record_type", "options"), &ICloud::query_records, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("list_zones", "database", "options"), &ICloud::list_zones, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("modify_zones", "create", "delete", "options"), &ICloud::modify_zones, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("list_subscriptions", "database", "options"), &ICloud::list_subscriptions, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("parse_notification", "payload"), &ICloud::parse_notification);
	ClassDB::bind_method(D_METHOD("subscribe", "database", "id", "options"), &ICloud::subscribe, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("unsubscribe", "database", "id", "options"), &ICloud::unsubscribe, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("cancel_operation", "operation"), &ICloud::cancel_operation);
}
