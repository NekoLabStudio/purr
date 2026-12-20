#include "core/io/marshalls.h"
#include "mutation_store.h"
#include "record_revision.h"

namespace {

dispatch_queue_t mutation_queue() {
	static dispatch_queue_t queue = dispatch_queue_create("icloud.record-changes", DISPATCH_QUEUE_SERIAL);
	return queue;
}

String mutation_root(const ICloud *p_cloud) {
	// Never mix the signed-out profile with a cloud outbox. A known local
	// account can enqueue while offline, but sending requires confirmation.
	const String key = p_cloud->get_account_key();
	if (key.is_empty()) {
		return String();
	}
	const String owner = (p_cloud->get_container() + "/" + key).sha256_text();
	return ProjectSettings::get_singleton()->globalize_path("user://purr/cloudkit/" + owner);
}

NSURL *outbox(const String &p_directory) {
	return [NSURL fileURLWithPath:ns_string(p_directory) isDirectory:YES];
}

Dictionary local_failure(NSError *p_error, const String &p_code) {
	if (p_error) {
		return AppleBridge::result(p_error, p_code);
	}
	Dictionary error = invalid("The queued CloudKit changes could not be read.");
	error["error"] = p_code;
	return error;
}

bool storable(const Variant &p_value, int p_depth = 0) {
	if (p_depth > 3) {
		return false;
	}
	switch (p_value.get_type()) {
		case Variant::NIL:
		case Variant::BOOL:
		case Variant::INT:
		case Variant::FLOAT:
		case Variant::STRING:
		case Variant::PACKED_BYTE_ARRAY:
			return true;
		case Variant::ARRAY: {
			const Array values = p_value;
			for (const Variant &value : values) {
				if (!storable(value, p_depth + 1)) {
					return false;
				}
			}
			return true;
		}
		case Variant::DICTIONARY: {
			const Dictionary values = p_value;
			for (const KeyValue<Variant, Variant> &entry : values) {
				if (entry.key.get_type() != Variant::STRING || !storable(entry.value, p_depth + 1)) {
					return false;
				}
			}
			return true;
		}
		default: return false;
	}
}

// Preserve the server change tag but never archive CKAsset's temporary URL.
// Game fields and asset bytes travel in the Variant payload.
NSData *encode_batch(const RecordContext &p_context, const Array &p_records, const Array &p_deleted, bool p_atomic) {
	Array records;
	HashSet<String> names;
	for (const Variant &entry : p_deleted) {
		if (entry.get_type() != Variant::STRING || !valid_name(entry) || names.has(entry)) {
			return nil;
		}
		names.insert(entry);
	}
	for (const Variant &entry : p_records) {
		if (entry.get_type() != Variant::DICTIONARY) {
			return nil;
		}
		const Dictionary input = entry;
		const String name = input.get("name", "");
		const String type = input.get("type", "");
		if (!valid_name(name) || !valid_field(type) || names.has(name) || input.get("fields", Variant()).get_type() != Variant::DICTIONARY || !storable(input["fields"]) || !p_context.apply_fields(input, nil)) {
			return nil;
		}
		names.insert(name);
		Dictionary item;
		item["name"] = name;
		item["type"] = type;
		item["fields"] = input["fields"];
		if (input.has("parent")) {
			item["parent"] = input["parent"];
		}
		if (input.has("revision")) {
			CKRecord *record = p_context.resolve(input["revision"], CKRecord.class);
			if (!record || ![record.recordID.recordName isEqual:ns_string(name)] || ![record.recordType isEqual:ns_string(type)] || [record isKindOfClass:CKShare.class]) {
				return nil;
			}
			NSData *revision = CloudRecordRevision::encode(record);
			if (!revision) {
				return nil;
			}
			item["system"] = AppleBridge::bytes(revision);
		}
		records.push_back(item);
	}
	Dictionary options;
	options["container"] = p_context.alternate;
	options["atomic"] = p_atomic;
	if (![p_context.zone isEqual:CKRecordZone.defaultRecordZone.zoneID]) {
		options["zone"] = godot_string(p_context.zone.zoneName);
	}
	if (p_context.scope == ICloud::DATABASE_SHARED) {
		options["owner"] = godot_string(p_context.zone.ownerName);
	}
	Dictionary batch;
	batch["version"] = 1;
	batch["database"] = p_context.scope;
	batch["options"] = options;
	batch["records"] = records;
	batch["deleted"] = p_deleted;
	int size = 0;
	PackedByteArray data;
	if (encode_variant(batch, nullptr, size) != OK || data.resize(size) != OK || encode_variant(batch, data.ptrw(), size) != OK) {
		return nil;
	}
	return AppleBridge::data(data);
}

Dictionary decode_batch(NSData *p_data, uint64_t p_generation) {
	Variant decoded;
	int used = 0;
	if (!p_data.length || p_data.length > INT32_MAX || decode_variant(decoded, (const uint8_t *)p_data.bytes, p_data.length, &used) != OK ||
			(NSUInteger)used != p_data.length || decoded.get_type() != Variant::DICTIONARY) {
		return Dictionary();
	}
	Dictionary batch = decoded;
	if (int(batch.get("version", 0)) != 1 || batch.get("database", Variant()).get_type() != Variant::INT ||
			batch.get("options", Variant()).get_type() != Variant::DICTIONARY || batch.get("records", Variant()).get_type() != Variant::ARRAY || batch.get("deleted", Variant()).get_type() != Variant::ARRAY) {
		return Dictionary();
	}
	const int scope = batch["database"];
	if (scope < ICloud::DATABASE_PRIVATE || scope > ICloud::DATABASE_SHARED) {
		return Dictionary();
	}
	const Dictionary options = batch["options"];
	RecordContext context{ ICloud::Database(scope), record_zone(ICloud::Database(scope), options), p_generation, options.get("container", "") };
	if (!context.zone || options.has("policy")) {
		return Dictionary();
	}
	Array records = batch["records"];
	for (const Variant &value : records) {
		if (value.get_type() != Variant::DICTIONARY) {
			return Dictionary();
		}
		Dictionary item = value;
		if (item.has("system")) {
			const PackedByteArray bytes = item["system"];
			if (bytes.is_empty()) {
				return Dictionary();
			}
			CKRecord *record = CloudRecordRevision::decode(AppleBridge::data(bytes), context.zone, ns_string(item.get("name", "")), ns_string(item.get("type", "")));
			if (!record) {
				return Dictionary();
			}
			item.erase("system");
			item["revision"] = context.handle(record);
		}
	}
	return batch;
}

} // namespace

Signal ICloud::queue_record_changes(Database p_scope, const Array &p_records, const Array &p_deleted, const Dictionary &p_options) {
	const String path = mutation_root(this);
	if (path.is_empty() || !scope_database(p_scope, p_options)) {
		return fail_now("unavailable", "Queue changes only for a known iCloud account and configured container.");
	}
#if TARGET_OS_TV
	if (!bool(p_options.get("allow_eviction", false))) {
		return fail_now("unsupported", "The system can evict the tvOS queue. Set allow_eviction only for recoverable changes.");
	}
#endif
	RecordContext context{ p_scope, record_zone(p_scope, p_options), generation, alternate_container(p_options) };
	const bool atomic = p_options.get("atomic", false);
	if (!context.zone || (p_records.is_empty() && p_deleted.is_empty()) || int(p_options.get("policy", SAVE_IF_UNCHANGED)) != SAVE_IF_UNCHANGED ||
			(atomic && [context.zone isEqual:CKRecordZone.defaultRecordZone.zoneID])) {
		return fail_now("invalid_argument", "Use conditional changes, with atomic operations only in a custom zone.");
	}
	Ref<ICloudCall> call = begin_call();
	const Array records = p_records.duplicate(true);
	const Array removed = p_deleted.duplicate();
	dispatch_async(mutation_queue(), ^{
		NSData *data = encode_batch(context, records, removed, atomic);
		if (!data) {
			call->finish(invalid("Check the record data, distinct names and revision handles."));
			return;
		}
		NSError *error = nil;
		NSString *name = CloudMutationStore::append(outbox(path), data, &error);
		if (!name) {
			call->finish(local_failure(error, "write_failed"));
			return;
		}
		Dictionary answer = result(nil);
		answer["id"] = godot_string(name);
		call->finish(answer);
	});
	return Signal(call.ptr(), SNAME("completed"));
}

Signal ICloud::list_pending_changes() {
	return read_pending_changes(false);
}

Signal ICloud::read_pending_changes(bool p_oldest_only) {
	const String path = mutation_root(this);
	if (path.is_empty()) {
		return fail_now("unavailable", "No local iCloud account is identified.");
	}
	Ref<ICloudCall> call = begin_call();
	uint64_t identity = generation;
	dispatch_async(mutation_queue(), ^{
		NSURL *root = outbox(path);
		NSError *error = nil;
		NSArray *ids = CloudMutationStore::pending(root, p_oldest_only, &error);
		if (error) {
			call->finish(local_failure(error, "read_failed"));
			return;
		}
		Dictionary answer = result(nil);
		Array changes;
		for (NSString *name in ids) {
			NSURL *file = CloudMutationStore::path(root, name);
			Dictionary batch = file ? decode_batch([NSData dataWithContentsOfURL:file], identity) : Dictionary();
			if (batch.is_empty()) {
				if (p_oldest_only) {
					call->finish(local_failure(nil, "corrupt"));
					return;
				}
				// Listing the directory succeeded. Preserve valid entries and
				// identify individual batches the game may need to discard.
				batch["error"] = "corrupt";
			}
			batch["id"] = godot_string(name);
			changes.push_back(batch);
		}
		answer["changes"] = changes;
		call->finish(answer);
	});
	return Signal(call.ptr(), SNAME("completed"));
}

Signal ICloud::send_pending_changes(const String &p_id) {
	if (!is_available()) {
		return fail_now("unavailable", "Sending changes requires a confirmed iCloud account.");
	}
	if (sending.is_valid()) {
		return fail_now("busy", "Wait for the pending upload to finish.");
	}
	sending = begin_call();
	Signal listed = read_pending_changes(true);
	listed.connect(callable_mp(this, &ICloud::send_listed).bind(p_id), CONNECT_ONE_SHOT);
	return Signal(sending.ptr(), SNAME("completed"));
}

void ICloud::send_listed(const Dictionary &p_result, const String &p_id) {
	const Array batches = p_result.get("changes", Array());
	if (!bool(p_result.get("ok", false)) || batches.is_empty() || String(Dictionary(batches[0]).get("id", "")) != p_id || sending->generation != account_generation) {
		const Ref<ICloudCall> call = sending;
		sending.unref();
		call->finish(!bool(p_result.get("ok", false)) ? p_result : invalid("Send the oldest pending change first."));
		return;
	}
	const Dictionary batch = batches[0];
	Signal upload = modify_records(Database(int(batch["database"])), batch["records"], batch["deleted"], batch["options"]);
	upload.connect(callable_mp(this, &ICloud::sent).bind(p_id), CONNECT_ONE_SHOT);
}

void ICloud::sent(const Dictionary &p_result, const String &p_id) {
	const Ref<ICloudCall> call = sending;
	if (!bool(p_result.get("ok", false)) || call->generation != account_generation) {
		sending.unref();
		call->finish(p_result);
		return;
	}
	const String path = mutation_root(this);
	const Callable finished = callable_mp(this, &ICloud::finish_upload);
	const Dictionary committed = p_result;
	const String identifier = p_id;
	dispatch_async(mutation_queue(), ^{
		NSError *error = nil;
		[NSFileManager.defaultManager removeItemAtURL:CloudMutationStore::path(outbox(path), ns_string(identifier)) error:&error];
		Dictionary answer = committed.duplicate();
		if (error) {
			answer.merge(local_failure(error, "cleanup_failed"), true);
			answer["committed"] = true;
		}
		finished.call_deferred(answer);
	});
}

void ICloud::finish_upload(const Dictionary &p_result) {
	const Ref<ICloudCall> call = sending;
	sending.unref();
	finish_call(call, p_result);
}

Signal ICloud::discard_pending_changes(const String &p_id) {
	const String path = mutation_root(this);
	if (path.is_empty()) {
		return fail_now("unavailable", "No local iCloud account is identified.");
	}
	if (sending.is_valid()) {
		return fail_now("busy", "Wait for the pending upload to finish.");
	}
	NSURL *file = CloudMutationStore::path(outbox(path), ns_string(p_id));
	if (!file) {
		return fail_now("invalid_argument", "Use the ID of a pending change.");
	}
	Ref<ICloudCall> call = begin_call();
	dispatch_async(mutation_queue(), ^{
		NSError *error = nil;
		[NSFileManager.defaultManager removeItemAtURL:file error:&error];
		call->finish(error ? local_failure(error, "remove_failed") : result(nil));
	});
	return Signal(call.ptr(), SNAME("completed"));
}

void ICloud::bind_mutations() {
	ClassDB::bind_method(D_METHOD("queue_record_changes", "database", "records", "deleted", "options"), &ICloud::queue_record_changes, DEFVAL(Array()), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("list_pending_changes"), &ICloud::list_pending_changes);
	ClassDB::bind_method(D_METHOD("send_pending_changes", "id"), &ICloud::send_pending_changes);
	ClassDB::bind_method(D_METHOD("discard_pending_changes", "id"), &ICloud::discard_pending_changes);
}
