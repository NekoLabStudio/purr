// Included by game_center.mm so catalogue requests use its completion and account checks.
namespace {

using CatalogueCall = Ref<GameCenterCall>;

Dictionary catalogue_error(const String &p_code, const String &p_message) {
	Dictionary reply;
	reply["ok"] = false;
	reply["error"] = p_code;
	reply["message"] = p_message;
	return reply;
}

bool signed_in(const CatalogueCall &p_call) {
	GameCenter *center = GameCenter::get_singleton();
	if (!center->is_available()) {
		finish(p_call, catalogue_error("unavailable", "This build cannot use Game Center."));
	} else if (!center->is_authenticated()) {
		finish(p_call, catalogue_error("not_signed_in", "Call GameCenter.authenticate() first."));
	} else {
		return true;
	}
	return false;
}

#if defined(MACOS_ENABLED)
using PlayerImage = NSImage;
#else
using PlayerImage = UIImage;
#endif

// Read the platform image on the main queue. Retain the immutable CGImage so
// drawing, conversion and unpremultiplication run away from the game loop.
void deliver_image(CatalogueCall p_call, PlayerImage *p_image, NSError *p_error) {
	if (p_error || !p_image) {
		finish(p_call, p_error ? result(p_error) : catalogue_error("not_found", "Game Center returned no image."));
		return;
	}
	dispatch_async(dispatch_get_main_queue(), ^{
#if defined(MACOS_ENABLED)
		CGImageRef source = [p_image CGImageForProposedRect:nullptr context:nil hints:nil];
#else
		CGImageRef source = p_image.CGImage;
#endif
		if (!source || !CGImageGetWidth(source) || !CGImageGetHeight(source) || CGImageGetWidth(source) > 4096 || CGImageGetHeight(source) > 4096) {
			finish(p_call, catalogue_error("invalid_image", "Invalid Game Center image dimensions."));
			return;
		}
		CGImageRetain(source);
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
			const int width = (int)CGImageGetWidth(source);
			const int height = (int)CGImageGetHeight(source);
			PackedByteArray pixels;
			CGColorSpaceRef colour = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
			CGContextRef context = nullptr;
			if (colour && pixels.resize(width * height * 4) == OK) {
				context = CGBitmapContextCreate(pixels.ptrw(), width, height, 8, width * 4, colour, (uint32_t)kCGImageAlphaPremultipliedLast | (uint32_t)kCGBitmapByteOrder32Big);
			}
			CGColorSpaceRelease(colour);
			if (!context) {
				CGImageRelease(source);
				finish(p_call, catalogue_error("invalid_image", "Could not allocate the image buffer."));
				return;
			}
			CGContextSetBlendMode(context, kCGBlendModeCopy);
			CGContextDrawImage(context, CGRectMake(0, 0, width, height), source);
			CGContextRelease(context);
			CGImageRelease(source);
			uint8_t *pixel = pixels.ptrw();
			for (int i = 0; i < width * height; i++, pixel += 4) {
				const int alpha = pixel[3];
				if (alpha > 0 && alpha < 255) {
					for (int c = 0; c < 3; c++) {
						pixel[c] = MIN(255, (pixel[c] * 255 + alpha / 2) / alpha);
					}
				}
			}
			Dictionary reply = result(nil);
			reply["image"] = Image::create_from_data(width, height, false, Image::FORMAT_RGBA8, pixels);
			finish(p_call, reply);
		});
	});
}

Dictionary board_details(GKLeaderboard *p_board) {
	Dictionary info;
	info["id"] = ns_string(p_board.baseLeaderboardID);
	info["title"] = ns_string(p_board.title);
	info["group"] = ns_string(p_board.groupIdentifier);
	info["recurring"] = p_board.type == GKLeaderboardTypeRecurring;
	info["start"] = p_board.startDate.timeIntervalSince1970;
	info["next_start"] = p_board.nextStartDate.timeIntervalSince1970;
	info["duration"] = p_board.duration;
	return info;
}

Dictionary score_details(GKLeaderboardEntry *p_entry) {
	Dictionary score;
	if (p_entry) {
		score["rank"] = (int64_t)p_entry.rank;
		score["name"] = ns_string(p_entry.player.displayName);
		score["id"] = ns_string(p_entry.player.gamePlayerID);
		score["score"] = (int64_t)p_entry.score;
		score["formatted_score"] = ns_string(p_entry.formattedScore);
		score["context"] = (int64_t)p_entry.context;
		score["date"] = p_entry.date.timeIntervalSince1970;
		score["player"] = [p_entry.player.gamePlayerID isEqualToString:GKLocalPlayer.local.gamePlayerID];
	}
	return score;
}

} // namespace

Signal GameCenter::load_player_photo(const String &p_player_id, bool p_large) {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (signed_in(call)) {
		GKPlayer *player = p_player_id.is_empty() || p_player_id == call->player_id ? GKLocalPlayer.local : game_center_friend(p_player_id);
		if (!player) {
			finish(call, catalogue_error("not_found", "Load the friend first with GameCenter.load_friends()."));
		} else {
			[player loadPhotoForSize:p_large ? GKPhotoSizeNormal : GKPhotoSizeSmall withCompletionHandler:^(PlayerImage *image, NSError *error) {
				deliver_image(call, image, error);
			}];
		}
	}
	return completed;
}

Signal GameCenter::load_achievement_image(const String &p_id) {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (signed_in(call)) {
		NSString *key = game_center_ns_string(p_id);
		[GKAchievementDescription loadAchievementDescriptionsWithCompletionHandler:^(NSArray<GKAchievementDescription *> *items, NSError *error) {
			if (!error) {
				for (GKAchievementDescription *item in items) {
					if ([item.identifier isEqualToString:key]) {
						[item loadImageWithCompletionHandler:^(PlayerImage *image, NSError *image_error) {
							deliver_image(call, image, image_error);
						}];
						return;
					}
				}
			}
			finish(call, error ? result(error) : catalogue_error("not_found", "Unknown achievement ID."));
		}];
	}
	return completed;
}

Signal GameCenter::get_achievement_descriptions() {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (signed_in(call)) {
		[GKAchievementDescription loadAchievementDescriptionsWithCompletionHandler:^(NSArray<GKAchievementDescription *> *items, NSError *error) {
			Dictionary reply = result(error);
			Array descriptions;
			for (GKAchievementDescription *item in items) {
				Dictionary entry;
				entry["id"] = ns_string(item.identifier);
				entry["group"] = ns_string(item.groupIdentifier);
				entry["title"] = ns_string(item.title);
				entry["achieved"] = ns_string(item.achievedDescription);
				entry["unachieved"] = ns_string(item.unachievedDescription);
				entry["points"] = (int64_t)item.maximumPoints;
				entry["hidden"] = bool(item.isHidden);
				entry["replayable"] = bool(item.isReplayable);
				if (@available(macOS 14.0, iOS 17.0, tvOS 17.0, visionOS 1.0, *)) {
					if (item.rarityPercent) {
						entry["rarity"] = item.rarityPercent.doubleValue;
					}
				}
				descriptions.push_back(entry);
			}
			reply["descriptions"] = descriptions;
			finish(call, reply);
		}];
	}
	return completed;
}

Signal GameCenter::reset_achievements() {
	const CatalogueCall call = begin_call();
	if (signed_in(call)) {
		[GKAchievement resetAchievementsWithCompletionHandler:^(NSError *error) {
			finish(call, result(error));
		}];
	}
	return Signal(call.ptr(), SNAME("completed"));
}

// The game owns its save and knows which player earned progress offline. Only
// advance achievements and never resubmit an already completed achievement.
Signal GameCenter::sync_achievements(const String &p_player_id, const Dictionary &p_progress) {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	if (p_player_id.is_empty() || call->player_id != p_player_id) {
		finish(call, catalogue_error("account_changed", "Progress belongs to another Game Center player."));
		return completed;
	}
	NSMutableDictionary<NSString *, NSNumber *> *progress = [NSMutableDictionary dictionary];
	for (const KeyValue<Variant, Variant> &entry : p_progress) {
		if (entry.key.get_type() != Variant::STRING || String(entry.key).is_empty() || !entry.value.is_num() || !GameCenterRules::valid_percent(double(entry.value))) {
			finish(call, catalogue_error("invalid_request", "Expected achievement IDs and percentages from 0 to 100."));
			return completed;
		}
		progress[game_center_ns_string(entry.key)] = @(double(entry.value));
	}
	[GKAchievement loadAchievementsWithCompletionHandler:^(NSArray<GKAchievement *> *existing, NSError *error) {
		if (error) {
			finish(call, result(error));
			return;
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			GameCenter *center = GameCenter::get_singleton();
			if (!center) {
				return;
			}
			if (call->generation != center->get_generation() || call->player_id != center->get_game_player_id()) {
				finish(call, catalogue_error("account_changed", "Game Center player changed."));
				return;
			}
			for (GKAchievement *item in existing) {
				if (item.identifier && !GameCenterRules::should_report(progress[item.identifier].doubleValue, item.percentComplete)) {
					[progress removeObjectForKey:item.identifier];
				}
			}
			NSMutableArray *updates = [NSMutableArray array];
			for (NSString *key in progress) {
				if (GameCenterRules::should_report(progress[key].doubleValue, 0)) {
					GKAchievement *item = [[GKAchievement alloc] initWithIdentifier:key];
					item.percentComplete = progress[key].doubleValue;
					item.showsCompletionBanner = NO;
					[updates addObject:item];
				}
			}
			if (!updates.count) {
				finish(call, result(nil));
				return;
			}
			[GKAchievement reportAchievements:updates withCompletionHandler:^(NSError *report_error) {
				finish(call, result(report_error));
			}];
		});
	}];
	return completed;
}

Signal GameCenter::get_leaderboard_sets() {
	const CatalogueCall call = begin_call();
	if (signed_in(call)) {
		[GKLeaderboardSet loadLeaderboardSetsWithCompletionHandler:^(NSArray<GKLeaderboardSet *> *sets, NSError *error) {
			Dictionary reply = result(error);
			Array list;
			for (GKLeaderboardSet *item in sets) {
				Dictionary entry;
				entry["id"] = ns_string(item.identifier);
				entry["title"] = ns_string(item.title);
				entry["group"] = ns_string(item.groupIdentifier);
				list.push_back(entry);
			}
			reply["sets"] = list;
			finish(call, reply);
		}];
	}
	return Signal(call.ptr(), SNAME("completed"));
}

Signal GameCenter::get_leaderboards(const String &p_set_id) {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	void (^loaded)(NSArray<GKLeaderboard *> *, NSError *) = ^(NSArray<GKLeaderboard *> *boards, NSError *error) {
		Dictionary reply = result(error);
		Array list;
		for (GKLeaderboard *board in boards) {
			list.push_back(board_details(board));
		}
		reply["leaderboards"] = list;
		finish(call, reply);
	};
	if (p_set_id.is_empty()) {
		[GKLeaderboard loadLeaderboardsWithIDs:nil completionHandler:loaded];
	} else {
		NSString *key = game_center_ns_string(p_set_id);
		[GKLeaderboardSet loadLeaderboardSetsWithCompletionHandler:^(NSArray<GKLeaderboardSet *> *sets, NSError *error) {
			if (!error) {
				for (GKLeaderboardSet *item in sets) {
					if ([item.identifier isEqualToString:key]) {
						[item loadLeaderboardsWithHandler:loaded];
						return;
					}
				}
			}
			finish(call, error ? result(error) : catalogue_error("not_found", "Unknown leaderboard set ID."));
		}];
	}
	return completed;
}

Signal GameCenter::get_scores(const String &p_leaderboard_id, Scope p_scope, int p_count, int p_first, TimeScope p_time_scope, bool p_previous) {
	const CatalogueCall call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	if (p_first < 1 || p_scope < SCOPE_GLOBAL || p_scope > SCOPE_AROUND_PLAYER || p_time_scope < TIME_TODAY || p_time_scope > TIME_ALL_TIME) {
		finish(call, catalogue_error("invalid_request", "Check the player scope, time scope and starting rank."));
		return completed;
	}
	const NSUInteger count = CLAMP(p_count, 1, 100);
	const GKLeaderboardPlayerScope scope = p_scope == SCOPE_FRIENDS ? GKLeaderboardPlayerScopeFriendsOnly : GKLeaderboardPlayerScopeGlobal;
	const GKLeaderboardTimeScope time = (GKLeaderboardTimeScope)p_time_scope;
	void (^load)(GKLeaderboard *, NSError *) = ^(GKLeaderboard *board, NSError *error) {
		if (!board || error) {
			finish(call, error ? result(error) : catalogue_error("not_found", "Unknown leaderboard or occurrence."));
			return;
		}
		if (board.type == GKLeaderboardTypeRecurring && time != GKLeaderboardTimeScopeAllTime) {
			finish(call, catalogue_error("invalid_request", "Recurring leaderboards require TIME_ALL_TIME."));
			return;
		}
		void (^page)(NSUInteger) = ^(NSUInteger first) {
			[board loadEntriesForPlayerScope:scope timeScope:time range:NSMakeRange(first, count) completionHandler:^(GKLeaderboardEntry *local, NSArray<GKLeaderboardEntry *> *entries, NSInteger total, NSError *page_error) {
				Dictionary reply = result(page_error);
				Array scores;
				for (GKLeaderboardEntry *entry in entries) {
					scores.push_back(score_details(entry));
				}
				reply["scores"] = scores;
				reply["local"] = score_details(local);
				reply["total"] = (int64_t)total;
				reply["leaderboard"] = board_details(board);
				finish(call, reply);
			}];
		};
		if (p_scope != SCOPE_AROUND_PLAYER) {
			page(p_first);
			return;
		}
		[board loadEntriesForPlayerScope:scope timeScope:time range:NSMakeRange(1, 1) completionHandler:^(GKLeaderboardEntry *local, NSArray<GKLeaderboardEntry *> *entries, NSInteger total, NSError *rank_error) {
			if (rank_error) {
				finish(call, result(rank_error));
			} else {
				page((NSUInteger)MAX((NSInteger)1, local.rank - (NSInteger)(count / 2)));
			}
		}];
	};
	[GKLeaderboard loadLeaderboardsWithIDs:@[ game_center_ns_string(p_leaderboard_id) ] completionHandler:^(NSArray<GKLeaderboard *> *boards, NSError *error) {
		if (!error && p_previous && boards.firstObject) {
			if (boards.firstObject.type != GKLeaderboardTypeRecurring) {
				finish(call, catalogue_error("invalid_request", "Only recurring leaderboards have previous occurrences."));
				return;
			}
			[boards.firstObject loadPreviousOccurrenceWithCompletionHandler:load];
		} else {
			load(boards.firstObject, error);
		}
	}];
	return completed;
}
