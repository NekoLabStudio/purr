#pragma once

// ICloud: files in the player's iCloud through CloudKit's private database, on macOS, iOS and
// tvOS. Purr keeps saves here when configured. Records live in one zone
// ("Purr") so they can be listed without any index set up in CloudKit's dashboard. Each
// asynchronous call returns a signal that fires once with a Dictionary: {"ok", "error", ...}.
//
// Off unless the game names its iCloud container in icloud/container and its export preset
// has the matching entitlements (see the class reference).

#include "core/object/class_db.h"
#include "core/object/object.h"
#include "core/object/ref_counted.h"
#include "core/templates/hash_set.h"

// One call in flight; its completed signal is what ICloud's methods return.
class ICloudCall : public RefCounted {
	GDCLASS(ICloudCall, RefCounted);
	friend class ICloud;
	Callable completion;
	uint64_t generation = 0;

public:
	void finish(const Dictionary &p_result) { completion.call_deferred(Ref<ICloudCall>(this), p_result); }

protected:
	static void _bind_methods();
};

class ICloud : public Object {
	GDCLASS(ICloud, Object);

public:
	enum ShareRole {
		SHARE_ROLE_UNKNOWN,
		SHARE_ROLE_OWNER,
		SHARE_ROLE_ADMINISTRATOR,
		SHARE_ROLE_PRIVATE,
		SHARE_ROLE_PUBLIC,
	};
	enum ShareStatus {
		SHARE_STATUS_UNKNOWN,
		SHARE_STATUS_PENDING,
		SHARE_STATUS_ACCEPTED,
		SHARE_STATUS_REMOVED,
	};
	enum SharePermission {
		SHARE_PERMISSION_UNKNOWN,
		SHARE_NONE,
		SHARE_READ,
		SHARE_READ_WRITE,
	};
	enum Database {
		DATABASE_PRIVATE,
		DATABASE_PUBLIC,
		DATABASE_SHARED,
	};
	enum SavePolicy {
		SAVE_IF_UNCHANGED,
		SAVE_CHANGED_FIELDS,
		SAVE_ALL_FIELDS,
	};
	enum AccountStatus {
		ACCOUNT_UNCONFIGURED,
		ACCOUNT_CHECKING,
		ACCOUNT_AVAILABLE,
		ACCOUNT_SIGNED_OUT,
		ACCOUNT_RESTRICTED,
		ACCOUNT_TEMPORARILY_UNAVAILABLE,
		ACCOUNT_UNKNOWN,
	};

private:
	static ICloud *singleton;
	AccountStatus status = ACCOUNT_UNCONFIGURED;
	String account_key;
	String user_record_id;
	uint64_t generation = 0;
	Ref<ICloudCall> checking;
	void account_changed();
	void checked(uint64_t p_generation, int p_status, const String &p_user, const Dictionary &p_result);
	HashSet<Ref<ICloudCall>> pending;

	Ref<ICloudCall> sending;
	Signal read_pending_changes(bool p_oldest_only);
	void send_listed(const Dictionary &p_result, const String &p_id);
	void sent(const Dictionary &p_result, const String &p_id);
	void finish_upload(const Dictionary &p_result);
	static void bind_mutations();
	static void bind_records();
	static void bind_sharing();
	Signal fail_now(const String &p_error, const String &p_message);

protected:
	static void _bind_methods();

public:
	static ICloud *get_singleton() { return singleton; }

	// For the Objective-C side: a new call, and its result handed over on the main thread.
	Ref<ICloudCall> begin_call();
	void finish_call(const Ref<ICloudCall> &p_call, const Dictionary &p_result);

	Signal queue_record_changes(Database p_scope, const Array &p_records, const Array &p_deleted = Array(), const Dictionary &p_options = Dictionary());
	Signal list_pending_changes();
	Signal send_pending_changes(const String &p_id);
	Signal discard_pending_changes(const String &p_id);
	Signal fetch_database_changes(Database p_scope, const Dictionary &p_options = Dictionary());
	Signal fetch_zone_changes(Database p_scope, const Dictionary &p_options);
	Signal fetch_container_user(const String &p_container);
	Signal fetch_records(Database p_scope, const Array &p_ids, const Dictionary &p_options = Dictionary());
	Signal modify_records(Database p_scope, const Array &p_records, const Array &p_deleted = Array(), const Dictionary &p_options = Dictionary());
	Signal query_records(Database p_scope, const String &p_type, const Dictionary &p_options = Dictionary());
	Signal list_zones(Database p_scope, const Dictionary &p_options = Dictionary());
	Signal modify_zones(const PackedStringArray &p_create, const PackedStringArray &p_delete, const Dictionary &p_options = Dictionary());
	Dictionary parse_notification(const Dictionary &p_payload) const;
	Signal list_subscriptions(Database p_scope, const Dictionary &p_options = Dictionary());
	Signal subscribe(Database p_scope, const String &p_id, const Dictionary &p_options = Dictionary());
	Signal unsubscribe(Database p_scope, const String &p_id, const Dictionary &p_options = Dictionary());
	bool cancel_operation(const Signal &p_operation);
	Array take_share_invitations();
	Signal fetch_share_metadata(const String &p_url);
	Signal accept_share(const Dictionary &p_metadata);
	Signal create_share(const String &p_zone, const String &p_title, const Dictionary &p_root = Dictionary());
	Signal fetch_share(const String &p_zone, const String &p_name = "", const String &p_owner = "");
	Signal set_share_participant(const Dictionary &p_share, const String &p_participant_id, SharePermission p_permission);
	Signal invite_to_share(const Dictionary &p_share, const String &p_email, SharePermission p_permission = SHARE_READ);
	Signal remove_share(const Dictionary &p_share);
	bool can_show_share() const;
	Error show_share(const Dictionary &p_share);
	Signal refresh_account();
	AccountStatus get_account_status() const { return status; }
	String get_user_record_id() const;
	String get_account_key() const;
	String get_container() const;
	bool is_available() const;
	Signal save_file(const String &p_name, const PackedByteArray &p_data, const Dictionary &p_metadata = Dictionary());
	Signal load_file(const String &p_name);
	Signal list_files();
	Signal delete_file(const String &p_name);

	ICloud();
	~ICloud();
};

VARIANT_ENUM_CAST(ICloud::AccountStatus);
VARIANT_ENUM_CAST(ICloud::Database);
VARIANT_ENUM_CAST(ICloud::SavePolicy);
VARIANT_ENUM_CAST(ICloud::SharePermission);
VARIANT_ENUM_CAST(ICloud::ShareRole);
VARIANT_ENUM_CAST(ICloud::ShareStatus);
