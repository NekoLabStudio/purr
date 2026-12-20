#include "modules/purr/apple_presentation.h"

#if TARGET_OS_OSX
#import "platform/macos/godot_application_delegate.h"
#else
#import "drivers/apple_embedded/godot_app_delegate_apple_embedded.h"
#endif

namespace {

// UIKit and AppKit can deliver invitations before the engine is initialised.
// Keep only the native metadata until scripts request it.
NSMutableArray<CKShareMetadata *> *invitations = nil;

void receive_share(CKShareMetadata *p_metadata) {
	if (!p_metadata) {
		return;
	}
	if (!invitations) {
		invitations = [NSMutableArray array];
	}
	for (CKShareMetadata *existing in invitations) {
		if ([existing.containerIdentifier isEqual:p_metadata.containerIdentifier] && [existing.share.recordID isEqual:p_metadata.share.recordID]) {
			return;
		}
	}
	[invitations addObject:p_metadata];
	ICloud *cloud = ICloud::get_singleton();
	if (cloud && [p_metadata.containerIdentifier isEqual:container.containerIdentifier]) {
		cloud->call_deferred(SNAME("emit_signal"), SNAME("share_invitation_received"));
	}
}

Dictionary share_info(CKShare *p_share, ICloud::Database p_scope, uint64_t p_generation) {
	RecordContext context{ p_scope, p_share.recordID.zoneID, p_generation };
	Dictionary info;
	info["name"] = godot_string(p_share.recordID.recordName);
	info["zone"] = godot_string(context.zone.zoneName);
	info["owner"] = p_scope == ICloud::DATABASE_SHARED ? godot_string(context.zone.ownerName) : String();
	info["title"] = godot_string(p_share[CKShareTitleKey]);
	info["url"] = godot_string(p_share.URL.absoluteString);
	info["revision"] = context.handle(p_share);
	info["permission"] = (int)p_share.currentUserParticipant.permission;
	info["role"] = (int)p_share.currentUserParticipant.role;
	Array participants;
	for (CKShareParticipant *participant in p_share.participants) {
		Dictionary person;
		person["id"] = godot_string(participant.participantID);
		person["role"] = (int)participant.role;
		person["permission"] = (int)participant.permission;
		person["status"] = (int)participant.acceptanceStatus;
		participants.push_back(person);
	}
	info["participants"] = participants;
	return info;
}

Dictionary invitation_info(CKShareMetadata *p_metadata, uint64_t p_generation) {
	RecordContext context{ ICloud::DATABASE_SHARED, p_metadata.share.recordID.zoneID, p_generation };
	Dictionary info;
	info["invitation"] = context.handle(p_metadata);
	info["zone"] = godot_string(context.zone.zoneName);
	info["owner"] = godot_string(context.zone.ownerName);
	info["title"] = godot_string(p_metadata.share[CKShareTitleKey]);
	info["permission"] = (int)p_metadata.participantPermission;
	info["role"] = (int)p_metadata.participantRole;
	info["status"] = (int)p_metadata.participantStatus;
	if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)) {
		info["root"] = godot_string(p_metadata.hierarchicalRootRecordID.recordName);
	}
	return info;
}

Ref<CloudHandle> share_handle(const Dictionary &p_share) {
	Variant revision = p_share.get("revision", Variant());
	if (revision.get_type() != Variant::OBJECT) {
		return Ref<CloudHandle>();
	}
	Ref<CloudHandle> token = revision;
	if (token.is_null() || !token->alternate.is_empty() || token->generation != account_generation || ![token->value isKindOfClass:CKShare.class] || [token->zone.zoneName isEqual:ZONE_NAME]) {
		return Ref<CloudHandle>();
	}
	return token;
}

void save_share(Ref<ICloudCall> p_call, CKShare *p_share, CKRecord *p_root, CKDatabase *p_db, uint64_t p_generation) {
	if (p_generation != account_generation) {
		p_call->finish(invalid("The iCloud account changed."));
		return;
	}
	NSArray *records = p_root ? @[ p_root, p_share ] : @[ p_share ];
	CKModifyRecordsOperation *operation = [[CKModifyRecordsOperation alloc] initWithRecordsToSave:records recordIDsToDelete:nil];
	operation.atomic = YES;
	operation.savePolicy = CKRecordSaveIfServerRecordUnchanged;
	operation.modifyRecordsCompletionBlock = ^(NSArray *saved, NSArray *deleted, NSError *error) {
		Dictionary answer = result(error);
		for (CKRecord *record in saved) {
			if ([record isKindOfClass:CKShare.class]) {
				answer["share"] = share_info((CKShare *)record, ICloud::DATABASE_PRIVATE, p_generation);
			}
		}
		if (!error && !answer.has("share")) {
			answer = invalid("CloudKit returned no saved share.");
			answer["error"] = "incomplete";
		}
		p_call->finish(answer);
	};
	submit(p_call, p_db, operation);
}

void sharing_changed(NSError *p_error, bool p_stopped, uint64_t p_generation) {
	ICloud *cloud = ICloud::get_singleton();
	if (cloud && p_generation == account_generation) {
		Dictionary answer = result(p_error);
		answer["stopped"] = p_stopped;
		cloud->call_deferred(SNAME("emit_signal"), SNAME("sharing_changed"), answer);
	}
}

} // namespace

#if TARGET_OS_OSX
@interface GodotApplicationDelegate (PurrCloudSharing)
@end
@implementation GodotApplicationDelegate (PurrCloudSharing)
- (void)application:(NSApplication *)application userDidAcceptCloudKitShareWithMetadata:(CKShareMetadata *)metadata {
	receive_share(metadata);
}
@end

static NSSharingService *sharing_service;
@interface PurrSharingDelegate : NSObject <NSCloudSharingServiceDelegate>
@property(nonatomic) uint64_t generation;
@end
@implementation PurrSharingDelegate
- (void)sharingService:(NSSharingService *)service didSaveShare:(CKShare *)share {
	sharing_changed(nil, false, self.generation);
}
- (void)sharingService:(NSSharingService *)service didStopSharing:(CKShare *)share {
	sharing_changed(nil, true, self.generation);
}
- (void)sharingService:(NSSharingService *)service didCompleteForItems:(NSArray *)items error:(NSError *)error {
	if (error) {
		sharing_changed(error, false, self.generation);
	}
	sharing_service = nil;
}
@end
#else
@interface PurrCloudLaunch : NSObject <UIApplicationDelegate, UIWindowSceneDelegate>
@end
@interface GDTAppDelegate (PurrCloudSharing)
@end
@implementation GDTAppDelegate (PurrCloudSharing)
+ (void)load {
	[self addService:[PurrCloudLaunch new]];
}
- (void)windowScene:(UIWindowScene *)scene userDidAcceptCloudKitShareWithMetadata:(CKShareMetadata *)metadata {
	receive_share(metadata);
}
@end

@implementation PurrCloudLaunch
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
	receive_share(options.cloudKitShareMetadata);
}
@end

#if !TARGET_OS_TV
@interface PurrSharingDelegate : NSObject <UICloudSharingControllerDelegate>
@property(nonatomic) uint64_t generation;
@end
@implementation PurrSharingDelegate
- (NSString *)itemTitleForCloudSharingController:(UICloudSharingController *)controller {
	return controller.share[CKShareTitleKey];
}
- (void)cloudSharingController:(UICloudSharingController *)controller failedToSaveShareWithError:(NSError *)error {
	sharing_changed(error, false, self.generation);
}
- (void)cloudSharingControllerDidSaveShare:(UICloudSharingController *)controller {
	sharing_changed(nil, false, self.generation);
}
- (void)cloudSharingControllerDidStopSharing:(UICloudSharingController *)controller {
	sharing_changed(nil, true, self.generation);
}
@end
#endif
#endif

#if !TARGET_OS_TV
static PurrSharingDelegate *sharing_delegate;
#endif

namespace {
void clear_sharing() {
	invitations = nil;
#if TARGET_OS_OSX
	sharing_service.delegate = nil;
	sharing_service = nil;
#endif
#if !TARGET_OS_TV
	sharing_delegate = nil;
#endif
}
} // namespace

Array ICloud::take_share_invitations() {
	Array pending_invites;
	if (!is_available()) {
		return pending_invites;
	}
	for (CKShareMetadata *metadata in invitations) {
		if ([metadata.containerIdentifier isEqual:container.containerIdentifier] && ![metadata.share.recordID.zoneID.zoneName isEqual:ZONE_NAME]) {
			pending_invites.push_back(invitation_info(metadata, generation));
		}
	}
	invitations = nil;
	return pending_invites;
}

Signal ICloud::fetch_share_metadata(const String &p_url) {
	if (!is_available()) {
		return fail_now("unavailable", "Checking an invitation requires a confirmed account.");
	}
	NSURL *url = [NSURL URLWithString:ns_string(p_url)];
	if (![url.scheme.lowercaseString isEqual:@"https"] || !url.host.length) {
		return fail_now("invalid_argument", "Expected a CloudKit share URL.");
	}
	Ref<ICloudCall> call = begin_call();
	uint64_t identity = generation;
	CKContainer *current = container;
	[current fetchShareMetadataWithURL:url completionHandler:^(CKShareMetadata *metadata, NSError *error) {
		Dictionary answer = result(error);
		if (!error) {
			if (![metadata.containerIdentifier isEqual:current.containerIdentifier] || [metadata.share.recordID.zoneID.zoneName isEqual:ZONE_NAME]) {
				answer = invalid("Invitation is outside the configured container or refers to the save zone.");
			} else {
				answer["metadata"] = invitation_info(metadata, identity);
			}
		}
		call->finish(answer);
	}];
	return Signal(call.ptr(), SNAME("completed"));
}

Signal ICloud::accept_share(const Dictionary &p_metadata) {
	if (!is_available()) {
		return fail_now("unavailable", "Accepting an invitation requires a confirmed account.");
	}
	RecordContext context{ DATABASE_SHARED, record_zone(DATABASE_SHARED, p_metadata), generation };
	CKShareMetadata *metadata = context.resolve(p_metadata.get("invitation", Variant()), CKShareMetadata.class);
	if (!metadata || ![metadata.containerIdentifier isEqual:container.containerIdentifier]) {
		return fail_now("invalid_argument", "Fetch current share metadata for this account.");
	}
	Ref<ICloudCall> call = begin_call();
	[container acceptShareMetadata:metadata completionHandler:^(CKShare *share, NSError *error) {
		Dictionary answer = result(error);
		if (share) {
			answer["share"] = share_info(share, DATABASE_SHARED, context.generation);
		} else if (!error) {
			answer = invalid("CloudKit returned no accepted share.");
			answer["error"] = "incomplete";
		}
		call->finish(answer);
	}];
	return Signal(call.ptr(), SNAME("completed"));
}

Signal ICloud::create_share(const String &p_zone, const String &p_title, const Dictionary &p_root) {
	if (!is_available()) {
		return fail_now("unavailable", "Creating a share requires a confirmed account.");
	}
	Dictionary options;
	options["zone"] = p_zone;
	RecordContext context{ DATABASE_PRIVATE, record_zone(DATABASE_PRIVATE, options), generation };
	if (p_zone.is_empty() || !context.zone || p_title.is_empty()) {
		return fail_now("invalid_argument", "Use a dedicated custom zone and a non-empty title.");
	}
	CKShare *share = nil;
	CKRecord *root = nil;
	if (p_root.is_empty()) {
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)) {
			share = [[CKShare alloc] initWithRecordZoneID:context.zone];
		} else {
			return fail_now("unsupported", "Zone sharing requires macOS 12 or later.");
		}
	} else {
		root = [context.resolve(p_root.get("revision", Variant()), CKRecord.class) copy];
		if (!root || root.share || [root isKindOfClass:CKShare.class] || ![root.recordID.recordName isEqual:ns_string(p_root.get("name", ""))]) {
			return fail_now("invalid_argument", "Fetch an unshared root record in this zone.");
		}
		share = [[CKShare alloc] initWithRootRecord:root];
	}
	share[CKShareTitleKey] = ns_string(p_title);
	share.publicPermission = CKShareParticipantPermissionNone;
	Ref<ICloudCall> call = begin_call();
	save_share(call, share, root, database(), generation);
	return Signal(call.ptr(), SNAME("completed"));
}

Signal ICloud::fetch_share(const String &p_zone, const String &p_name, const String &p_owner) {
	if (!is_available()) {
		return fail_now("unavailable", "Loading a share requires a confirmed account.");
	}
	Dictionary options;
	options["zone"] = p_zone;
	options["owner"] = p_owner;
	Database scope = p_owner.is_empty() ? DATABASE_PRIVATE : DATABASE_SHARED;
	RecordContext context{ scope, record_zone(scope, options), generation };
	if (p_zone.is_empty() || !context.zone) {
		return fail_now("invalid_argument", "Invalid shared zone.");
	}
	NSString *name = ns_string(p_name);
	if (p_name.utf8().length() > 255) {
		return fail_now("invalid_argument", "Share name is too long.");
	}
	if (p_name.is_empty()) {
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)) {
			name = CKRecordNameZoneWideShare;
		} else {
			return fail_now("unsupported", "Zone sharing requires macOS 12 or later.");
		}
	}
	CKRecordID *record = [[CKRecordID alloc] initWithRecordName:name zoneID:context.zone];
	Ref<ICloudCall> call = begin_call();
	[scope_database(scope) fetchRecordWithID:record completionHandler:^(CKRecord *fetched, NSError *error) {
		Dictionary answer = result(error);
		if ([fetched isKindOfClass:CKShare.class]) {
			answer["share"] = share_info((CKShare *)fetched, scope, context.generation);
		} else if (!error) {
			answer = invalid("The requested record is not a share.");
		}
		call->finish(answer);
	}];
	return Signal(call.ptr(), SNAME("completed"));
}

Signal ICloud::set_share_participant(const Dictionary &p_share, const String &p_participant_id, SharePermission p_permission) {
	Ref<CloudHandle> token = share_handle(p_share);
	if (!is_available() || token.is_null() || token->scope != DATABASE_PRIVATE) {
		return fail_now("unavailable", "Fetch the current owner's share first.");
	}
	if (p_permission < SHARE_NONE || p_permission > SHARE_READ_WRITE) {
		return fail_now("invalid_argument", "Unknown share permission.");
	}
	CKShare *share = [token->value copy];
	for (CKShareParticipant *participant in share.participants) {
		if ([participant.participantID isEqual:ns_string(p_participant_id)] && participant.role == CKShareParticipantRolePrivateUser) {
			if (p_permission == SHARE_NONE) {
				[share removeParticipant:participant];
			} else {
				participant.permission = (CKShareParticipantPermission)p_permission;
			}
			Ref<ICloudCall> call = begin_call();
			save_share(call, share, nil, database(), generation);
			return Signal(call.ptr(), SNAME("completed"));
		}
	}
	return fail_now("invalid_argument", "Expected an existing private participant identifier.");
}

Signal ICloud::invite_to_share(const Dictionary &p_share, const String &p_email, SharePermission p_permission) {
	Ref<CloudHandle> token = share_handle(p_share);
	if (!is_available() || token.is_null() || token->scope != DATABASE_PRIVATE) {
		return fail_now("unavailable", "Fetch the current owner's share first.");
	}
	if (p_email.strip_edges().is_empty() || (p_permission != SHARE_READ && p_permission != SHARE_READ_WRITE)) {
		return fail_now("invalid_argument", "Provide an email address and a read or read-write permission.");
	}
	CKShare *share = [token->value copy];
	CKDatabase *db = database();
	Ref<ICloudCall> call = begin_call();
	[container fetchShareParticipantWithEmailAddress:ns_string(p_email.strip_edges()) completionHandler:^(CKShareParticipant *participant, NSError *error) {
		if (error || !participant) {
			call->finish(error ? result(error) : invalid("No participant matched the address."));
			return;
		}
		for (CKShareParticipant *existing in share.participants) {
			if ([existing.participantID isEqual:participant.participantID]) {
				call->finish(invalid("Already a participant."));
				return;
			}
		}
		participant.permission = (CKShareParticipantPermission)p_permission;
		[share addParticipant:participant];
		save_share(call, share, nil, db, token->generation);
	}];
	return Signal(call.ptr(), SNAME("completed"));
}

Signal ICloud::remove_share(const Dictionary &p_share) {
	Ref<CloudHandle> token = share_handle(p_share);
	if (!is_available() || token.is_null()) {
		return fail_now("unavailable", "Fetch the current share first.");
	}
	CKShare *share = token->value;
	Ref<ICloudCall> call = begin_call();
	[scope_database(token->scope) deleteRecordWithID:share.recordID completionHandler:^(CKRecordID *record, NSError *error) {
		call->finish(result(error));
	}];
	return Signal(call.ptr(), SNAME("completed"));
}

bool ICloud::can_show_share() const {
#if TARGET_OS_TV
	return false;
#else
	return is_available() && [NSBundle.mainBundle.infoDictionary[@"CKSharingSupported"] boolValue];
#endif
}

Error ICloud::show_share(const Dictionary &p_share) {
#if TARGET_OS_TV
	return ERR_UNAVAILABLE;
#else
	if (!can_show_share() || !NSThread.isMainThread) {
		return ERR_UNAVAILABLE;
	}
	Ref<CloudHandle> token = share_handle(p_share);
	if (token.is_null()) {
		return ERR_INVALID_PARAMETER;
	}
	CKShare *share = token->value;
	PurrSharingDelegate *delegate = [PurrSharingDelegate new];
	delegate.generation = generation;
#if TARGET_OS_OSX
	if (sharing_service) {
		return ERR_BUSY;
	}
	NSSharingService *service = [NSSharingService sharingServiceNamed:NSSharingServiceNameCloudSharing];
	NSItemProvider *provider = [NSItemProvider new];
	[provider registerCloudKitShare:share container:container];
	if (![service canPerformWithItems:@[ provider ]]) {
		return ERR_UNAVAILABLE;
	}
	sharing_delegate = delegate;
	sharing_service = service;
	service.delegate = delegate;
	[service performWithItems:@[ provider ]];
	return OK;
#else
	UICloudSharingController *controller = [[UICloudSharingController alloc] initWithShare:share container:container];
	controller.delegate = delegate;
	controller.availablePermissions = UICloudSharingPermissionAllowPrivate | UICloudSharingPermissionAllowReadOnly | UICloudSharingPermissionAllowReadWrite;
	controller.modalPresentationStyle = UIModalPresentationFormSheet;
	const Error shown = AppleBridge::present(controller);
	if (shown == OK) {
		sharing_delegate = delegate;
	}
	return shown;
#endif
#endif
}

void ICloud::bind_sharing() {
	BIND_ENUM_CONSTANT(SHARE_ROLE_UNKNOWN);
	BIND_ENUM_CONSTANT(SHARE_ROLE_OWNER);
	BIND_ENUM_CONSTANT(SHARE_ROLE_ADMINISTRATOR);
	BIND_ENUM_CONSTANT(SHARE_ROLE_PRIVATE);
	BIND_ENUM_CONSTANT(SHARE_ROLE_PUBLIC);
	BIND_ENUM_CONSTANT(SHARE_STATUS_UNKNOWN);
	BIND_ENUM_CONSTANT(SHARE_STATUS_PENDING);
	BIND_ENUM_CONSTANT(SHARE_STATUS_ACCEPTED);
	BIND_ENUM_CONSTANT(SHARE_STATUS_REMOVED);
	BIND_ENUM_CONSTANT(SHARE_PERMISSION_UNKNOWN);
	BIND_ENUM_CONSTANT(SHARE_NONE);
	BIND_ENUM_CONSTANT(SHARE_READ);
	BIND_ENUM_CONSTANT(SHARE_READ_WRITE);
	ClassDB::bind_method(D_METHOD("take_share_invitations"), &ICloud::take_share_invitations);
	ClassDB::bind_method(D_METHOD("fetch_share_metadata", "url"), &ICloud::fetch_share_metadata);
	ClassDB::bind_method(D_METHOD("accept_share", "metadata"), &ICloud::accept_share);
	ClassDB::bind_method(D_METHOD("create_share", "zone", "title", "root"), &ICloud::create_share, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("fetch_share", "zone", "name", "owner"), &ICloud::fetch_share, DEFVAL(""), DEFVAL(""));
	ClassDB::bind_method(D_METHOD("set_share_participant", "share", "participant_id", "permission"), &ICloud::set_share_participant);
	ClassDB::bind_method(D_METHOD("invite_to_share", "share", "email", "permission"), &ICloud::invite_to_share, DEFVAL(SHARE_READ));
	ClassDB::bind_method(D_METHOD("remove_share", "share"), &ICloud::remove_share);
	ClassDB::bind_method(D_METHOD("can_show_share"), &ICloud::can_show_share);
	ClassDB::bind_method(D_METHOD("show_share", "share"), &ICloud::show_share);
	ADD_SIGNAL(MethodInfo("share_invitation_received"));
	ADD_SIGNAL(MethodInfo("sharing_changed", PropertyInfo(Variant::DICTIONARY, "result")));
}
