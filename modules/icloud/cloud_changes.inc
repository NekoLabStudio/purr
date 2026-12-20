// Application-owned sync. Commit the returned token with the corresponding
// data, never before applying it. No dependency on the save zone's snapshot.
namespace {

struct CloudCheckpoint {
	String scope;
	CKServerChangeToken *previous = nil;

	bool load(const Dictionary &p_options) {
		if (!p_options.has("token")) {
			return true;
		}
		if (p_options["token"].get_type() != Variant::DICTIONARY) {
			return false;
		}
		const Dictionary token = p_options["token"];
		if (String(token.get("scope", "")) != scope || token.get("data", Variant()).get_type() != Variant::PACKED_BYTE_ARRAY) {
			return false;
		}
		const PackedByteArray bytes = token["data"];
		if (bytes.is_empty()) {
			return false;
		}
		previous = [NSKeyedUnarchiver unarchivedObjectOfClass:CKServerChangeToken.class fromData:AppleBridge::data(bytes) error:nil];
		return previous != nil;
	}

	Dictionary complete(CKServerChangeToken *p_next, NSError *p_error) const {
		if (p_error) {
			return result(p_error);
		}
		NSData *data = p_next ? [NSKeyedArchiver archivedDataWithRootObject:p_next requiringSecureCoding:YES error:nil] : nil;
		if (!data.length) {
			Dictionary failure = invalid("CloudKit did not return a valid change token.");
			failure["error"] = "incomplete";
			return failure;
		}
		Dictionary token;
		token["scope"] = scope;
		token["data"] = AppleBridge::bytes(data);
		Dictionary answer = result(nil);
		answer["token"] = token;
		return answer;
	}
};

String checkpoint_scope(CKDatabase *p_db, const String &p_container, const String &p_user, CKRecordZoneID *p_zone) {
	// Hash each opaque name independently to avoid ambiguous separators.
	return (p_container.sha256_text() + "/" + p_user.sha256_text() + "/" + itos(p_db.databaseScope) + "/" +
			godot_string(p_zone.zoneName).sha256_text() + "/" + godot_string(p_zone.ownerName).sha256_text()).sha256_text();
}

} // namespace

Signal ICloud::fetch_database_changes(Database p_scope, const Dictionary &p_options) {
	if (p_scope == DATABASE_PUBLIC) {
		return fail_now("unsupported", "Refresh public data with queries and query subscriptions.");
	}
	CKDatabase *db = scope_database(p_scope, p_options);
	if (!db || !is_available()) {
		return fail_now("unavailable", "Database changes require a configured container and confirmed account.");
	}
	CloudCheckpoint checkpoint{ checkpoint_scope(db, godot_string(selected_container(p_options).containerIdentifier), user_record_id, nil) };
	if (!checkpoint.load(p_options)) {
		return fail_now("invalid_token", "The change token does not belong to this database and user.");
	}
	CKFetchDatabaseChangesOperation *operation = [[CKFetchDatabaseChangesOperation alloc] initWithPreviousServerChangeToken:checkpoint.previous];
	operation.fetchAllChanges = YES;
	NSMutableSet<CKRecordZoneID *> *changed = [NSMutableSet set];
	NSMutableSet<CKRecordZoneID *> *deleted = [NSMutableSet set];
	operation.recordZoneWithIDChangedBlock = ^(CKRecordZoneID *zone) {
		[deleted removeObject:zone];
		[changed addObject:zone];
	};
	void (^removed)(CKRecordZoneID *) = ^(CKRecordZoneID *zone) {
		[changed removeObject:zone];
		[deleted addObject:zone];
	};
	operation.recordZoneWithIDWasDeletedBlock = removed;
	operation.recordZoneWithIDWasPurgedBlock = removed;
	if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)) {
		operation.recordZoneWithIDWasDeletedDueToUserEncryptedDataResetBlock = removed;
	}
	Ref<ICloudCall> call = begin_call();
	operation.fetchDatabaseChangesCompletionBlock = ^(CKServerChangeToken *token, BOOL more, NSError *error) {
		Dictionary answer = checkpoint.complete(more ? nil : token, error);
		if (bool(answer["ok"])) {
			for (NSSet *set in @[ changed, deleted ]) {
				Array zones;
				for (CKRecordZoneID *zone in set) {
					if ([zone.zoneName isEqual:ZONE_NAME] || [zone isEqual:CKRecordZone.defaultRecordZone.zoneID]) {
						continue;
					}
					Dictionary entry;
					entry["zone"] = godot_string(zone.zoneName);
					if (p_scope == DATABASE_SHARED) {
						entry["owner"] = godot_string(zone.ownerName);
					}
					zones.push_back(entry);
				}
				answer[set == changed ? "changed" : "deleted"] = zones;
			}
		}
		call->finish(answer);
	};
	return submit(call, db, operation);
}

Signal ICloud::fetch_zone_changes(Database p_scope, const Dictionary &p_options) {
	if (p_scope == DATABASE_PUBLIC) {
		return fail_now("unsupported", "Public databases do not have custom zones.");
	}
	CKDatabase *db = scope_database(p_scope, p_options);
	if (!db || !is_available()) {
		return fail_now("unavailable", "Zone changes require a configured container and confirmed account.");
	}
	RecordContext context{ p_scope, record_zone(p_scope, p_options), generation, alternate_container(p_options) };
	if (!context.zone || [context.zone isEqual:CKRecordZone.defaultRecordZone.zoneID]) {
		return fail_now("invalid_argument", "Specify a custom zone and its owner for shared data.");
	}
	CloudCheckpoint checkpoint{ checkpoint_scope(db, godot_string(selected_container(p_options).containerIdentifier), user_record_id, context.zone) };
	if (!checkpoint.load(p_options)) {
		return fail_now("invalid_token", "The change token does not belong to this database, user and zone.");
	}
	CKFetchRecordZoneChangesConfiguration *config = [CKFetchRecordZoneChangesConfiguration new];
	config.previousServerChangeToken = checkpoint.previous;
	CKFetchRecordZoneChangesOperation *operation = [[CKFetchRecordZoneChangesOperation alloc] initWithRecordZoneIDs:@[ context.zone ] configurationsByRecordZoneID:@{ context.zone : config }];
	operation.fetchAllChanges = YES;
	NSMutableDictionary<NSString *, CKRecord *> *changed = [NSMutableDictionary dictionary];
	NSMutableSet<NSString *> *deleted = [NSMutableSet set];
	__block NSError *item_error = nil;
	__block CKServerChangeToken *next = nil;
	void (^received)(CKRecordID *, CKRecord *, NSError *) = ^(CKRecordID *name, CKRecord *record, NSError *error) {
		if (error) {
			item_error = error;
		} else if (record && ![record isKindOfClass:CKShare.class]) {
			[deleted removeObject:name.recordName];
			changed[name.recordName] = record;
		}
	};
#if defined(MACOS_ENABLED) && __MAC_OS_X_VERSION_MIN_REQUIRED < 120000
	if (@available(macOS 12.0, *)) {
		operation.recordWasChangedBlock = received;
	} else {
		operation.recordChangedBlock = ^(CKRecord *record) { received(record.recordID, record, nil); };
	}
#else
	operation.recordWasChangedBlock = received;
#endif
	operation.recordWithIDWasDeletedBlock = ^(CKRecordID *record, CKRecordType type) {
		if (![type isEqual:CKRecordTypeShare]) {
			[changed removeObjectForKey:record.recordName];
			[deleted addObject:record.recordName];
		}
	};
	operation.recordZoneFetchCompletionBlock = ^(CKRecordZoneID *zone, CKServerChangeToken *token, NSData *data, BOOL more, NSError *error) {
		if (error) {
			item_error = error;
		}
		next = more ? nil : token;
	};
	Ref<ICloudCall> call = begin_call();
	operation.fetchRecordZoneChangesCompletionBlock = ^(NSError *error) {
		Dictionary answer = checkpoint.complete(next, item_error ?: error);
		if (bool(answer["ok"])) {
			Dictionary records = context.records(changed.allValues, nil);
			if (!bool(records["ok"])) {
				call->finish(records);
				return;
			}
			answer["records"] = records["records"];
			PackedStringArray names;
			for (NSString *name in deleted) {
				names.push_back(godot_string(name));
			}
			answer["deleted"] = names;
		}
		call->finish(answer);
	};
	return submit(call, db, operation);
}


Signal ICloud::fetch_container_user(const String &p_container) {
	Dictionary options;
	options["container"] = p_container;
	CKContainer *selected = selected_container(options);
	if (!selected) {
		return fail_now("unconfigured", "The selected iCloud container is not configured and entitled.");
	}
	Ref<ICloudCall> call = begin_call();
	[selected fetchUserRecordIDWithCompletionHandler:^(CKRecordID *user, NSError *error) {
		Dictionary answer = result(error);
		if (!error && user.recordName.length) {
			answer["user_record_id"] = godot_string(user.recordName);
		} else if (!error) {
			answer = invalid("CloudKit did not return a user record.");
			answer["error"] = "unavailable";
		}
		call->finish(answer);
	}];
	return Signal(call.ptr(), SNAME("completed"));
}
