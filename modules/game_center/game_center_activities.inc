// Activities and challenges from App Store Connect. Keep the Apple definitions in
// GameKit and pass only the fields the game can use to its scripts.
namespace {
Dictionary properties_of(NSDictionary<NSString *, NSString *> *p_values) {
	Dictionary values;
	for (NSString *key in p_values) {
		values[ns_string(key)] = ns_string(p_values[key]);
	}
	return values;
}

Dictionary unavailable_activity() {
	return catalogue_error("unavailable", "Game Center activities and challenges require OS 26 or later.");
}
} // namespace

bool GameCenter::supports_activities() const {
	if (@available(macOS 26.0, iOS 26.0, tvOS 26.0, visionOS 26.0, *)) {
		return is_available();
	}
	return false;
}

Signal GameCenter::get_activity_definitions() {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	if (@available(macOS 26.0, iOS 26.0, tvOS 26.0, visionOS 26.0, *)) {
		[GKGameActivityDefinition loadGameActivityDefinitionsWithCompletionHandler:^(NSArray<GKGameActivityDefinition *> *definitions, NSError *error) {
			Dictionary reply = result(error);
			Array list;
			for (GKGameActivityDefinition *item in definitions) {
				Dictionary definition;
				definition["id"] = ns_string(item.identifier);
				definition["title"] = ns_string(item.title);
				definition["description"] = ns_string(item.details);
				definition["group"] = ns_string(item.groupIdentifier);
				definition["properties"] = properties_of(item.defaultProperties);
				definition["party_codes"] = bool(item.supportsPartyCode);
				definition["min_players"] = item.minPlayers.intValue;
				definition["max_players"] = item.maxPlayers.intValue;
				definition["unlimited"] = bool(item.supportsUnlimitedPlayers);
				definition["play_style"] = (int)item.playStyle;
				list.push_back(definition);
			}
			reply["activities"] = list;
			finish(call, reply);
		}];
	} else {
		finish(call, unavailable_activity());
	}
	return completed;
}

Signal GameCenter::get_challenge_definitions() {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	if (@available(macOS 26.0, iOS 26.0, tvOS 26.0, visionOS 26.0, *)) {
		[GKChallengeDefinition loadChallengeDefinitionsWithCompletionHandler:^(NSArray<GKChallengeDefinition *> *definitions, NSError *error) {
			Dictionary reply = result(error);
			Array list;
			for (GKChallengeDefinition *item in definitions) {
				Dictionary definition;
				definition["id"] = ns_string(item.identifier);
				definition["title"] = ns_string(item.title);
				definition["description"] = ns_string(item.details);
				definition["group"] = ns_string(item.groupIdentifier);
				definition["leaderboard"] = ns_string(item.leaderboard.baseLeaderboardID);
				definition["repeatable"] = bool(item.isRepeatable);
				list.push_back(definition);
			}
			reply["challenges"] = list;
			finish(call, reply);
		}];
	} else {
		finish(call, unavailable_activity());
	}
	return completed;
}

Dictionary GameCenter::get_activity() const {
	Dictionary snapshot;
	if (@available(macOS 26.0, iOS 26.0, tvOS 26.0, visionOS 26.0, *)) {
		GKGameActivity *activity = party;
		if (activity && !current_player.is_empty() && current_player == get_game_player_id()) {
			snapshot["id"] = ns_string(activity.identifier);
			snapshot["definition"] = ns_string(activity.activityDefinition.identifier);
			snapshot["party_code"] = ns_string(activity.partyCode);
			snapshot["party_url"] = ns_string(activity.partyURL.absoluteString);
			snapshot["properties"] = properties_of(activity.properties);
			snapshot["paused"] = activity.state == GKGameActivityStatePaused;
			snapshot["duration"] = activity.duration;
		}
	}
	return snapshot;
}

Signal GameCenter::start_activity(const String &p_id, const Dictionary &p_properties, const String &p_party_code) {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	if (!listener) {
		finish(call, catalogue_error("not_signed_in", "Call GameCenter.authenticate() before starting an activity."));
		return completed;
	}
	if (@available(macOS 26.0, iOS 26.0, tvOS 26.0, visionOS 26.0, *)) {
		NSString *code = game_center_ns_string(p_party_code);
		if (p_id.is_empty() || (code.length && ![GKGameActivity isValidPartyCode:code])) {
			finish(call, catalogue_error("invalid_request", "Check the activity ID and party code."));
			return completed;
		}
		NSMutableDictionary *overrides = [NSMutableDictionary dictionary];
		for (const KeyValue<Variant, Variant> &entry : p_properties) {
			if (entry.key.get_type() != Variant::STRING || entry.value.get_type() != Variant::STRING) {
				finish(call, catalogue_error("invalid_request", "Activity properties require string keys and values."));
				return completed;
			}
			overrides[game_center_ns_string(entry.key)] = game_center_ns_string(entry.value);
		}
		const uint64_t request = ++activity_serial;
		[GKGameActivityDefinition loadGameActivityDefinitionsWithIDs:@[ game_center_ns_string(p_id) ] completionHandler:^(NSArray<GKGameActivityDefinition *> *definitions, NSError *error) {
			dispatch_async(dispatch_get_main_queue(), ^{
				GameCenter *center = GameCenter::get_singleton();
				if (!center) {
					return;
				}
				if (call->generation != center->get_generation() || call->player_id != center->get_game_player_id() || activity_serial != request) {
					finish(call, catalogue_error("cancelled", "The activity request was superseded."));
					return;
				}
				GKGameActivityDefinition *definition = definitions.firstObject;
				if (error || !definition) {
					finish(call, error ? result(error) : catalogue_error("not_found", "Unknown Game Center activity."));
					return;
				}
				if (code.length && !definition.supportsPartyCode) {
					finish(call, catalogue_error("invalid_request", "This game activity does not support party codes."));
					return;
				}
				if ((code.length || definition.supportsPartyCode || definition.maxPlayers.intValue > 1 || definition.supportsUnlimitedPlayers) && center->is_multiplayer_restricted()) {
					finish(call, catalogue_error("restricted", "Multiplayer is restricted for this player."));
					return;
				}
				NSError *start_error = nil;
				GKGameActivity *activity = code.length ? [GKGameActivity startWithDefinition:definition partyCode:code error:&start_error] : [GKGameActivity startWithDefinition:definition error:&start_error];
				if (start_error || !activity) {
					finish(call, start_error ? result(start_error) : catalogue_error("failed", "Game Center did not start the activity."));
					return;
				}
				if (overrides.count) {
					NSMutableDictionary *properties = [activity.properties mutableCopy];
					[properties addEntriesFromDictionary:overrides];
					activity.properties = properties;
				}
				game_center_set_party(activity);
				Dictionary reply = result(nil);
				reply["activity"] = center->get_activity();
				finish(call, reply);
			});
		}];
	} else {
		finish(call, unavailable_activity());
	}
	return completed;
}

Error GameCenter::set_activity_paused(bool p_paused) {
	if (@available(macOS 26.0, iOS 26.0, tvOS 26.0, visionOS 26.0, *)) {
		if (get_activity().is_empty()) {
			return ERR_DOES_NOT_EXIST;
		}
		if (p_paused) {
			[(GKGameActivity *)party pause];
		} else {
			[(GKGameActivity *)party resume];
		}
		return OK;
	}
	return ERR_UNAVAILABLE;
}

Error GameCenter::show_challenge(const String &p_id) {
#if !TARGET_OS_TV && !TARGET_OS_VISION
	if (@available(macOS 26.0, iOS 26.0, *)) {
		if (!listener || is_multiplayer_restricted()) {
			return ERR_UNAUTHORIZED;
		}
		if (p_id.is_empty()) {
			return ERR_INVALID_PARAMETER;
		}
		if (GKAccessPoint.shared.isPresentingGameCenter) {
			return ERR_BUSY;
		}
		[GKAccessPoint.shared triggerAccessPointWithChallengeDefinitionID:game_center_ns_string(p_id) handler:nil];
		return OK;
	}
#endif
	return ERR_UNAVAILABLE;
}
