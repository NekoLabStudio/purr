// Apple's headers first: GameController's (which GameKit brings in) use the name Key, which
// Godot also defines.
#include "game_center_internal.h"

#include "game_center.h"

#include "core/io/image.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "modules/purr/apple_bridge.h"
#include "modules/purr/apple_presentation.h"

#if defined(MACOS_ENABLED)
#import <Security/Security.h>
#endif

GameCenter *GameCenter::singleton = nullptr;

void GameCenterCall::_bind_methods() {
	ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
}

String game_center_string(NSString *p_string) {
	return p_string ? String::utf8(p_string.UTF8String) : String();
}

NSString *game_center_ns_string(const String &p_string) {
	return [NSString stringWithUTF8String:p_string.utf8().get_data()];
}

namespace {

String ns_string(NSString *p_string) {
	return game_center_string(p_string);
}

// Every call's result: ok, and on failure a short error code and Game Center's own message.
Dictionary result(NSError *p_error) {
	const bool game_center = [p_error.domain isEqualToString:GKErrorDomain];
	String code = game_center && p_error.code == GKErrorNotAuthenticated ? "not_signed_in" : game_center && p_error.code == GKErrorCancelled ? "cancelled" : "failed";
	if (@available(iOS 14.5, macOS 11.3, tvOS 14.5, visionOS 1.0, *)) {
		if (game_center && p_error.code == GKErrorFriendListRestricted) {
			code = "restricted";
		} else if (game_center && p_error.code == GKErrorFriendListDenied) {
			code = "denied";
		} else if (game_center && p_error.code == GKErrorFriendListDescriptionMissing) {
			code = "unconfigured";
		}
	}
	return AppleBridge::result(p_error, code);
}

// Game Center's handlers run on any thread: results go back to Godot's main thread.
void finish_on_main(const Ref<GameCenterCall> &p_call, const Dictionary &p_result) {
	if (GameCenter *center = GameCenter::get_singleton()) {
		center->finish_call(p_call, p_result);
	}
}

void finish(const Ref<GameCenterCall> &p_call, const Dictionary &p_result) {
	callable_mp_static(&finish_on_main).call_deferred(p_call, p_result);
}

void present(GameCenterViewController *p_controller) {
	ERR_FAIL_COND_MSG(game_center_present(p_controller) != OK, "Game Center needs an active window with no other sheet open.");
}

void dismiss(GameCenterViewController *p_controller) {
	game_center_dismiss(p_controller);
}

// On macOS, a build without the Game Center entitlement (run from the editor, or a Steam-only
// export) shouldn't prompt for Game Center sign-in. Apple's other platforms can't read their own
// entitlements; the export plugin checks them there.
bool has_game_center_entitlement() {
#if defined(MACOS_ENABLED)
	static bool read = false;
	static bool entitled = false;
	if (!read) {
		read = true;
		SecTaskRef task = SecTaskCreateFromSelf(kCFAllocatorDefault);
		if (task != nullptr) {
			CFTypeRef value = SecTaskCopyValueForEntitlement(task, CFSTR("com.apple.developer.game-center"), nullptr);
			if (value != nullptr && CFGetTypeID(value) == CFBooleanGetTypeID()) {
				entitled = CFBooleanGetValue((CFBooleanRef)value);
			}
			if (value != nullptr) {
				CFRelease(value);
			}
			CFRelease(task);
		}
	}
	return entitled;
#else
	return [[NSBundle.mainBundle objectForInfoDictionaryKey:@"PurrGameCenter"] boolValue];
#endif
}

} // namespace

// Shows one of Game Center's screens (sign-in, invites) over the game, and closes it.
Error game_center_present(GameCenterViewController *p_controller) {
	return AppleBridge::present(p_controller);
}

void game_center_dismiss(GameCenterViewController *p_controller) {
#if defined(MACOS_ENABLED)
	[p_controller.presentingViewController dismissViewController:p_controller];
#else
	[p_controller dismissViewControllerAnimated:YES completion:nil];
#endif
}

namespace {

uint64_t activity_serial = 0;
GKInvite *accepted_invite = nil;
NSMutableDictionary<NSString *, GKPlayer *> *friends = nil;

} // namespace

GKInvite *game_center_take_invite() {
	GKInvite *invite = accepted_invite;
	accepted_invite = nil;
	return invite;
}

GKPlayer *game_center_friend(const String &p_player_id) {
	return friends[game_center_ns_string(p_player_id)];
}

// Invites and parties arriving from Game Center, and the invite screen's outcome. GameKit keeps
// only weak references to both, so one of each lives as long as the game.
@interface GameCenterListener : NSObject <GKLocalPlayerListener, GKMatchmakerViewControllerDelegate, GKGameCenterControllerDelegate>
@property(nonatomic) uint64_t generation;
@property(nonatomic, copy) NSString *account;
@end

@implementation GameCenterListener

// Legacy group invitations hand control to the game. Real-time matches can
// also use a player group, so only consume those invitations for a subscriber.
- (void)player:(GKPlayer *)player didAcceptInvite:(GKInvite *)invite {
	dispatch_async(dispatch_get_main_queue(), ^{
		GameCenter *center = GameCenter::get_singleton();
		if (!center || center->get_generation() != self.generation || center->is_multiplayer_restricted() || ![self.account isEqualToString:GKLocalPlayer.local.gamePlayerID]) {
			return;
		}
		const int64_t group = invite.playerGroup;
		if (group && center->has_connections(SNAME("invite_accepted"))) {
			[GKMatchmaker.sharedMatchmaker matchForInvite:invite completionHandler:^(GKMatch *match, NSError *error) {
				[match disconnect];
			}];
			center->emit_signal(SNAME("invite_accepted"), group);
			return;
		}
		accepted_invite = invite;
		center->emit_signal(SNAME("match_invite_accepted"), ns_string(invite.sender.gamePlayerID));
	});
}

- (void)player:(GKPlayer *)player wantsToPlayGameActivity:(GKGameActivity *)activity completionHandler:(void (^)(BOOL handled))completionHandler API_AVAILABLE(ios(26.0), macos(26.0), tvos(26.0), visionos(26.0)) {
	dispatch_async(dispatch_get_main_queue(), ^{
		GameCenter *center = GameCenter::get_singleton();
		if (!center || center->get_generation() != self.generation || ![self.account isEqualToString:GKLocalPlayer.local.gamePlayerID]) {
			completionHandler(NO);
			return;
		}
		const bool party_requested = activity.partyCode && center->has_connections(SNAME("party_joined"));
		const bool interested = center->has_connections(SNAME("activity_requested"));
		if ((!interested && !party_requested) || (center->is_multiplayer_restricted() && (activity.partyCode || activity.activityDefinition.maxPlayers.intValue > 1 || activity.activityDefinition.supportsUnlimitedPlayers))) {
			completionHandler(NO);
			return;
		}
		[activity start];
		game_center_set_party(activity);
		completionHandler(YES);
		if (interested) {
			center->emit_signal(SNAME("activity_requested"), center->get_activity());
		}
		if (party_requested) {
			center->emit_signal(SNAME("party_joined"), ns_string(activity.partyCode));
		}
	});
}

- (void)matchmakerViewControllerWasCancelled:(GKMatchmakerViewController *)viewController {
	dismiss(viewController);
}

- (void)matchmakerViewController:(GKMatchmakerViewController *)viewController didFailWithError:(NSError *)error {
	dismiss(viewController);
}

- (void)gameCenterViewControllerDidFinish:(GKGameCenterViewController *)gameCenterViewController {
	dismiss(gameCenterViewController);
}

// An invited player connected: the game handles the player group.
- (void)matchmakerViewController:(GKMatchmakerViewController *)viewController didFindMatch:(GKMatch *)match {
	[match disconnect];
	dismiss(viewController);
}

@end

namespace {

GameCenterListener *listener = nil;
id party = nil; // The GKGameActivity under way, on OS 26 and later.

} // namespace

id game_center_current_activity() {
	return party;
}

void game_center_set_party(id p_activity) {
	activity_serial++;
	if (@available(iOS 26.0, macOS 26.0, tvOS 26.0, visionOS 26.0, *)) {
		if (party != p_activity) {
			[(GKGameActivity *)party end];
		}
	}
	party = p_activity;
}

GameCenter::GameCenter() {
	singleton = this;
}

GameCenter::~GameCenter() {
	reset_turn_listener(false);
	if (handler_installed) {
		GKAccessPoint.shared.active = NO;
		GKLocalPlayer.local.authenticateHandler = nil;
	}
	if (listener) {
		[GKLocalPlayer.local unregisterListener:listener];
		listener = nil;
	}
	accepted_invite = nil;
	friends = nil;
	end_party();
	singleton = nullptr;
}

Ref<GameCenterCall> GameCenter::begin_call() {
	Ref<GameCenterCall> call;
	call.instantiate();
	call->player_id = get_game_player_id();
	call->generation = generation;
	pending.insert(call);
	return call;
}

void GameCenter::finish_call(const Ref<GameCenterCall> &p_call, const Dictionary &p_result) {
	if (!pending.erase(p_call)) {
		return;
	}
	if (!p_call->signing_in && (p_call->generation != generation || p_call->player_id != get_game_player_id())) {
		Dictionary changed;
		changed["ok"] = false;
		changed["error"] = "account_changed";
		changed["message"] = "The Game Center player changed during the request.";
		p_call->emit_signal(SNAME("completed"), changed);
		return;
	}
	p_call->emit_signal(SNAME("completed"), p_result);
}

void GameCenter::finish_sign_in(const Dictionary &p_result) {
	const String player = get_game_player_id();
	const bool changed = player != current_player || (listener != nil) != is_authenticated();
	if (changed) {
		generation++;
		reset_turn_listener(false);
		if (listener) {
			[GKLocalPlayer.local unregisterListener:listener];
			listener = nil;
		}
		accepted_invite = nil;
		friends = nil;
		end_party();
		current_player = player;
	}
	if (is_authenticated() && !listener) {
		listener = [GameCenterListener new];
		listener.generation = generation;
		listener.account = GKLocalPlayer.local.gamePlayerID;
		[GKLocalPlayer.local registerListener:listener];
		reset_turn_listener(true);
	}

	authenticating = false;
	last_answer = p_result.duplicate();
	Vector<Ref<GameCenterCall>> calls = waiting_for_sign_in;
	waiting_for_sign_in.clear();
	if (changed) {
		emit_signal(SNAME("authentication_changed"));
	}
	for (const Ref<GameCenterCall> &call : calls) {
		finish_call(call, p_result.duplicate());
	}
}

bool GameCenter::is_available() const {
	return has_game_center_entitlement();
}

Signal GameCenter::authenticate() {
	const Ref<GameCenterCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!is_available()) {
		Dictionary done;
		done["ok"] = false;
		done["error"] = "unavailable";
		done["message"] = "This build doesn't have the Game Center entitlement.";
		finish(call, done);
		return completed;
	}
	// Install the handler even when GameKit restored the player before the first request.
	// The initial callback registers the listener, just like subsequent sign-ins.
	if (handler_installed && !authenticating && current_player == get_game_player_id() && bool(last_answer["ok"]) == is_authenticated()) {
		finish(call, last_answer.duplicate());
		return completed;
	}
	call->signing_in = true;
	waiting_for_sign_in.push_back(call);
	if (handler_installed) {
		return completed;
	}
	authenticating = true;
	handler_installed = true;
	const ObjectID instance = get_instance_id();
	GKLocalPlayer.local.authenticateHandler = ^(id controller, NSError *error) {
		dispatch_async(dispatch_get_main_queue(), ^{
			GameCenter *center = GameCenter::get_singleton();
			if (!center || center->get_instance_id() != instance) {
				return;
			}
			if (controller) {
				const Error shown = game_center_present(controller);
				if (shown != OK) {
					GKLocalPlayer.local.authenticateHandler = nil;
					center->handler_installed = false;
					Dictionary failed;
					failed["ok"] = false;
					failed["error"] = shown == ERR_BUSY ? "busy" : "unavailable";
					failed["message"] = "Try signing in again when the game window is active and no other sheet is open.";
					center->finish_sign_in(failed);
				}
				return;
			}
			const bool signed_in = center->is_authenticated();
			Dictionary done = result(signed_in ? nil : error);
			if (!signed_in && !error) {
				done["ok"] = false;
				done["error"] = "not_signed_in";
				done["message"] = "The player isn't signed in to Game Center.";
			}
			done["player_name"] = center->get_player_name();
			center->finish_sign_in(done);
		});
	};
	return completed;
}

bool GameCenter::is_authenticated() const {
	return GKLocalPlayer.local.isAuthenticated;
}

String GameCenter::get_player_name() const {
	return GKLocalPlayer.local.isAuthenticated ? ns_string(GKLocalPlayer.local.displayName) : String();
}

String GameCenter::get_game_player_id() const {
	return is_authenticated() ? ns_string(GKLocalPlayer.local.gamePlayerID) : String();
}

String GameCenter::get_player_alias() const {
	return is_authenticated() ? ns_string(GKLocalPlayer.local.alias) : String();
}

bool GameCenter::is_multiplayer_restricted() const {
	return !is_authenticated() || GKLocalPlayer.local.isMultiplayerGamingRestricted;
}

bool GameCenter::is_personalized_communication_restricted() const {
	return !is_authenticated() || GKLocalPlayer.local.isPersonalizedCommunicationRestricted;
}

bool GameCenter::is_underage() const {
	return is_authenticated() && GKLocalPlayer.local.isUnderage;
}

String GameCenter::get_team_player_id() const {
	return GKLocalPlayer.local.isAuthenticated ? ns_string(GKLocalPlayer.local.teamPlayerID) : String();
}

Signal GameCenter::fetch_identity_verification() {
	const Ref<GameCenterCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	[GKLocalPlayer.local fetchItemsForIdentityVerificationSignature:^(NSURL *public_key_url, NSData *signature, NSData *salt, uint64_t timestamp, NSError *error) {
		Dictionary done = result(error);
		if (!error) {
			done["public_key_url"] = ns_string(public_key_url.absoluteString);
			done["signature"] = ns_string([signature base64EncodedStringWithOptions:0]);
			done["salt"] = ns_string([salt base64EncodedStringWithOptions:0]);
			done["timestamp"] = (int64_t)timestamp;
			done["team_player_id"] = ns_string(GKLocalPlayer.local.teamPlayerID);
			done["bundle_id"] = ns_string(NSBundle.mainBundle.bundleIdentifier);
		}
		finish(call, done);
	}];
	return completed;
}

#include "game_center_catalogue.inc"
#include "game_center_activities.inc"

Signal GameCenter::report_achievement(const String &p_id, double p_percent, bool p_banner) {
	const Ref<GameCenterCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	if (p_id.is_empty() || !GameCenterRules::valid_percent(p_percent)) {
		finish(call, catalogue_error("invalid_request", "Provide an achievement ID and a percentage from 0 to 100."));
		return completed;
	}
	GKAchievement *achievement = [[GKAchievement alloc] initWithIdentifier:[NSString stringWithUTF8String:p_id.utf8().get_data()]];
	achievement.percentComplete = p_percent;
	achievement.showsCompletionBanner = p_banner;
	[GKAchievement reportAchievements:@[ achievement ]
				withCompletionHandler:^(NSError *error) {
					finish(call, result(error));
				}];
	return completed;
}

Signal GameCenter::submit_score(const String &p_leaderboard_id, int64_t p_score, int64_t p_context) {
	const Ref<GameCenterCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	[GKLeaderboard submitScore:p_score
						context:(NSUInteger)p_context
						 player:GKLocalPlayer.local
				 leaderboardIDs:@[ [NSString stringWithUTF8String:p_leaderboard_id.utf8().get_data()] ]
			  completionHandler:^(NSError *error) {
				  finish(call, result(error));
			  }];
	return completed;
}

Signal GameCenter::get_achievements() {
	const Ref<GameCenterCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!signed_in(call)) {
		return completed;
	}
	[GKAchievement loadAchievementsWithCompletionHandler:^(NSArray<GKAchievement *> *achievements, NSError *error) {
		Dictionary done = result(error);
		Dictionary progress;
		for (GKAchievement *achievement in achievements) {
			progress[ns_string(achievement.identifier)] = achievement.percentComplete;
		}
		done["achievements"] = progress;
		finish(call, done);
	}];
	return completed;
}

void GameCenter::show_achievements() {
	ERR_FAIL_COND_MSG(!listener, "Sign in to Game Center (GameCenter.authenticate) before showing achievements.");
	GKGameCenterViewController *controller = [[GKGameCenterViewController alloc] initWithState:GKGameCenterViewControllerStateAchievements];
	controller.gameCenterDelegate = listener;
	present(controller);
}

void GameCenter::show_leaderboard(const String &p_leaderboard_id) {
	ERR_FAIL_COND_MSG(!listener, "Sign in to Game Center (GameCenter.authenticate) before showing leaderboards.");
	GKGameCenterViewController *controller = p_leaderboard_id.is_empty()
			? [[GKGameCenterViewController alloc] initWithState:GKGameCenterViewControllerStateLeaderboards]
			: [[GKGameCenterViewController alloc] initWithLeaderboardID:[NSString stringWithUTF8String:p_leaderboard_id.utf8().get_data()] playerScope:GKLeaderboardPlayerScopeGlobal timeScope:GKLeaderboardTimeScopeAllTime];
	controller.gameCenterDelegate = listener;
	present(controller);
}

void GameCenter::invite_players(int64_t p_player_group, int p_max_players) {
	ERR_FAIL_COND_MSG(!listener || is_multiplayer_restricted(), "Game Center multiplayer requires a signed-in player with multiplayer access. Call GameCenter.authenticate() first.");
	GKMatchRequest *request = [GKMatchRequest new];
	request.minPlayers = 2;
	request.maxPlayers = MAX(2, MIN(p_max_players, (int)[GKMatchRequest maxPlayersAllowedForMatchOfType:GKMatchTypePeerToPeer]));
	request.playerGroup = p_player_group;
	GKMatchmakerViewController *controller = [[GKMatchmakerViewController alloc] initWithMatchRequest:request];
	ERR_FAIL_NULL_MSG(controller, "Game Center couldn't open its invite screen.");
	controller.matchmakerDelegate = listener;
	if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
		controller.canStartWithMinimumPlayers = YES;
	}
	present(controller);
}

void GameCenter::set_access_point_active(bool p_active) {
	ERR_FAIL_COND_MSG(p_active && (!is_available() || !handler_installed), "Call GameCenter.authenticate() before enabling the access point.");
	GKAccessPoint.shared.active = p_active;
}

bool GameCenter::is_access_point_active() const {
	return is_available() && GKAccessPoint.shared.isActive;
}

bool GameCenter::is_access_point_visible() const {
	return is_available() && GKAccessPoint.shared.isVisible;
}

void GameCenter::set_access_point_location(AccessPointLocation p_location) {
	ERR_FAIL_INDEX((int)p_location, ACCESS_POINT_BOTTOM_TRAILING + 1);
	GKAccessPoint.shared.location = (GKAccessPointLocation)p_location;
}

GameCenter::AccessPointLocation GameCenter::get_access_point_location() const {
	return (AccessPointLocation)GKAccessPoint.shared.location;
}

Error GameCenter::show_dashboard(DashboardPage p_page) {
	if (!is_available() || !is_authenticated()) {
		return ERR_UNAUTHORIZED;
	}
	GKAccessPoint *point = GKAccessPoint.shared;
	if (point.isPresentingGameCenter) {
		return ERR_BUSY;
	}
	switch (p_page) {
		case DASHBOARD_HOME:
			[point triggerAccessPointWithState:GKGameCenterViewControllerStateDashboard handler:^{}];
			return OK;
		case DASHBOARD_PROFILE:
			[point triggerAccessPointWithState:GKGameCenterViewControllerStateLocalPlayerProfile handler:^{}];
			return OK;
		case DASHBOARD_FRIENDS:
			if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
				[point triggerAccessPointWithState:GKGameCenterViewControllerStateLocalPlayerFriendsList handler:^{}];
				return OK;
			}
			return ERR_UNAVAILABLE;
		case DASHBOARD_CHALLENGES:
		case DASHBOARD_ADD_FRIENDS:
#if !TARGET_OS_TV && !TARGET_OS_VISION
			if (@available(macOS 26.0, iOS 26.0, *)) {
				if (p_page == DASHBOARD_CHALLENGES) {
					[point triggerAccessPointForChallengesWithHandler:nil];
				} else {
					[point triggerAccessPointForFriendingWithHandler:nil];
				}
				return OK;
			}
#endif
			return ERR_UNAVAILABLE;
		default:
			return ERR_INVALID_PARAMETER;
	}
}

Error GameCenter::show_player_profile(const String &p_player_id) {
	if (!is_available() || !is_authenticated()) {
		return ERR_UNAUTHORIZED;
	}
	if (p_player_id == get_game_player_id()) {
		return show_dashboard(DASHBOARD_PROFILE);
	}
	if (@available(macOS 15.0, iOS 18.0, tvOS 18.0, visionOS 2.0, *)) {
		GKPlayer *player = game_center_friend(p_player_id);
		if (!player) {
			return ERR_DOES_NOT_EXIST;
		}
		if (GKAccessPoint.shared.isPresentingGameCenter) {
			return ERR_BUSY;
		}
		[GKAccessPoint.shared triggerAccessPointWithPlayer:player handler:nil];
		return OK;
	}
	return ERR_UNAVAILABLE;
}

Signal GameCenter::get_friends_authorization() {
	const Ref<GameCenterCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (!is_available() || !is_authenticated()) {
		Dictionary done;
		done["ok"] = false;
		done["error"] = is_available() ? "not_signed_in" : "unavailable";
		done["message"] = "Game Center friends require a signed-in player.";
		finish(call, done);
	} else if (@available(iOS 14.5, macOS 11.3, tvOS 14.5, visionOS 1.0, *)) {
		[GKLocalPlayer.local loadFriendsAuthorizationStatus:^(GKFriendsAuthorizationStatus status, NSError *error) {
			Dictionary done = result(error);
			if (!error) {
				done["status"] = (int)status;
			}
			finish(call, done);
		}];
	} else {
		Dictionary done;
		done["ok"] = false;
		done["error"] = "unavailable";
		done["message"] = "Game Center friends need a newer OS.";
		finish(call, done);
	}
	return completed;
}

// The player's Game Center friends: {"ok", "friends": [{"id", "name"}]}. The first time, Game
// Center asks the player whether to share them with the game.
Signal GameCenter::load_friends(const PackedStringArray &p_player_ids) {
	const Ref<GameCenterCall> call = begin_call();
	const Signal completed(call.ptr(), SNAME("completed"));
	if (@available(iOS 14.5, macOS 11.3, tvOS 14.5, visionOS 1.0, *)) {
		void (^received)(NSArray<GKPlayer *> *, NSError *) = ^(NSArray<GKPlayer *> *loaded, NSError *error) {
			Dictionary done = result(error);
			Array list;
			NSMutableDictionary<NSString *, GKPlayer *> *by_id = [NSMutableDictionary dictionary];
			for (GKPlayer *player in loaded) {
				by_id[player.gamePlayerID] = player;
				Dictionary entry;
				entry["id"] = ns_string(player.gamePlayerID);
				entry["team_player_id"] = ns_string(player.teamPlayerID);
				entry["name"] = ns_string(player.displayName);
				list.push_back(entry);
			}
			done["friends"] = list;
			dispatch_async(dispatch_get_main_queue(), ^{
				GameCenter *center = GameCenter::get_singleton();
				if (center && call->generation == center->get_generation() && call->player_id == center->get_game_player_id()) {
					friends = error ? nil : by_id;
				}
				if (center) {
					center->finish_call(call, done);
				}
			});
		};
		if (p_player_ids.is_empty()) {
			[GKLocalPlayer.local loadFriends:received];
		} else {
			NSMutableArray<NSString *> *ids = [NSMutableArray array];
			for (const String &player_id : p_player_ids) {
				[ids addObject:game_center_ns_string(player_id)];
			}
			[GKLocalPlayer.local loadFriendsWithIdentifiers:ids completionHandler:received];
		}
	} else {
		Dictionary done;
		done["ok"] = false;
		done["error"] = "unavailable";
		done["message"] = "Game Center friends need a newer OS.";
		done["friends"] = Array();
		finish(call, done);
	}
	return completed;
}

// Invites one friend (from load_friends()) without the invite screen, passing the player group.
void GameCenter::invite_friend(const String &p_player_id, int64_t p_player_group, int p_max_players) {
	ERR_FAIL_COND_MSG(!listener || is_multiplayer_restricted(), "Game Center multiplayer requires a signed-in player with multiplayer access. Call GameCenter.authenticate() first.");
	GKPlayer *player = game_center_friend(p_player_id);
	ERR_FAIL_NULL_MSG(player, "Load the player's friends (GameCenter.load_friends) before inviting one.");
	GKMatchRequest *request = [GKMatchRequest new];
	request.minPlayers = 2;
	request.maxPlayers = MAX(2, MIN(p_max_players, (int)[GKMatchRequest maxPlayersAllowedForMatchOfType:GKMatchTypePeerToPeer]));
	request.playerGroup = p_player_group;
	request.recipients = @[ player ];
	[GKMatchmaker.sharedMatchmaker findMatchForRequest:request
								 withCompletionHandler:^(GKMatch *match, NSError *error) {
									 // The friend accepted: the game handles the player group.
									 [match disconnect];
								 }];
}

static void party_started(const Dictionary &p_result) {
	if (!bool(p_result["ok"])) {
		ERR_PRINT(String(p_result["message"]));
	}
}

void GameCenter::start_party(const String &p_activity_id, const String &p_party_code) {
	ERR_FAIL_COND_MSG(p_party_code.is_empty(), "GameCenter.start_party() requires a party code.");
	Signal completed = start_activity(p_activity_id, Dictionary(), p_party_code);
	completed.connect(callable_mp_static(&party_started), CONNECT_ONE_SHOT);
}

void GameCenter::end_party() {
	game_center_set_party(nil);
}

void GameCenter::_bind_methods() {
	bind_turn_methods();
	ClassDB::bind_method(D_METHOD("supports_activities"), &GameCenter::supports_activities);
	ClassDB::bind_method(D_METHOD("get_activity_definitions"), &GameCenter::get_activity_definitions);
	ClassDB::bind_method(D_METHOD("get_challenge_definitions"), &GameCenter::get_challenge_definitions);
	ClassDB::bind_method(D_METHOD("start_activity", "id", "properties", "party_code"), &GameCenter::start_activity, DEFVAL(Dictionary()), DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("get_activity"), &GameCenter::get_activity);
	ClassDB::bind_method(D_METHOD("set_activity_paused", "paused"), &GameCenter::set_activity_paused);
	ClassDB::bind_method(D_METHOD("show_challenge", "id"), &GameCenter::show_challenge);
	ClassDB::bind_method(D_METHOD("end_activity"), &GameCenter::end_party);
	ADD_SIGNAL(MethodInfo("activity_requested", PropertyInfo(Variant::DICTIONARY, "activity")));
	BIND_ENUM_CONSTANT(PLAY_UNSPECIFIED);
	BIND_ENUM_CONSTANT(PLAY_SYNCHRONOUS);
	BIND_ENUM_CONSTANT(PLAY_ASYNCHRONOUS);
	BIND_ENUM_CONSTANT(MATCHMAKING_DEFAULT);
	BIND_ENUM_CONSTANT(MATCHMAKING_NEARBY);
	BIND_ENUM_CONSTANT(MATCHMAKING_AUTOMATIC);
	BIND_ENUM_CONSTANT(MATCHMAKING_INVITE);
	ClassDB::bind_method(D_METHOD("is_available"), &GameCenter::is_available);
	ClassDB::bind_method(D_METHOD("authenticate"), &GameCenter::authenticate);
	ClassDB::bind_method(D_METHOD("is_authenticated"), &GameCenter::is_authenticated);
	ClassDB::bind_method(D_METHOD("get_player_name"), &GameCenter::get_player_name);
	ClassDB::bind_method(D_METHOD("get_game_player_id"), &GameCenter::get_game_player_id);
	ClassDB::bind_method(D_METHOD("get_player_alias"), &GameCenter::get_player_alias);
	ClassDB::bind_method(D_METHOD("is_multiplayer_restricted"), &GameCenter::is_multiplayer_restricted);
	ClassDB::bind_method(D_METHOD("is_personalized_communication_restricted"), &GameCenter::is_personalized_communication_restricted);
	ClassDB::bind_method(D_METHOD("is_underage"), &GameCenter::is_underage);
	ClassDB::bind_method(D_METHOD("get_team_player_id"), &GameCenter::get_team_player_id);
	ClassDB::bind_method(D_METHOD("fetch_identity_verification"), &GameCenter::fetch_identity_verification);
	ClassDB::bind_method(D_METHOD("load_player_photo", "player_id", "large"), &GameCenter::load_player_photo, DEFVAL(String()), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_achievement_descriptions"), &GameCenter::get_achievement_descriptions);
	ClassDB::bind_method(D_METHOD("load_achievement_image", "id"), &GameCenter::load_achievement_image);
	ClassDB::bind_method(D_METHOD("reset_achievements"), &GameCenter::reset_achievements);
	ClassDB::bind_method(D_METHOD("sync_achievements", "player_id", "progress"), &GameCenter::sync_achievements);
	ClassDB::bind_method(D_METHOD("get_leaderboard_sets"), &GameCenter::get_leaderboard_sets);
	ClassDB::bind_method(D_METHOD("get_leaderboards", "set_id"), &GameCenter::get_leaderboards, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("report_achievement", "id", "percent", "banner"), &GameCenter::report_achievement, DEFVAL(100.0), DEFVAL(true));
	ClassDB::bind_method(D_METHOD("submit_score", "leaderboard_id", "score", "context"), &GameCenter::submit_score, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("get_achievements"), &GameCenter::get_achievements);
	ClassDB::bind_method(D_METHOD("get_scores", "leaderboard_id", "scope", "count", "first", "time_scope", "previous"), &GameCenter::get_scores, DEFVAL(SCOPE_GLOBAL), DEFVAL(10), DEFVAL(1), DEFVAL(TIME_ALL_TIME), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("show_achievements"), &GameCenter::show_achievements);
	ClassDB::bind_method(D_METHOD("show_leaderboard", "leaderboard_id"), &GameCenter::show_leaderboard, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("invite_players", "player_group", "max_players"), &GameCenter::invite_players);
	ClassDB::bind_method(D_METHOD("get_friends_authorization"), &GameCenter::get_friends_authorization);
	ClassDB::bind_method(D_METHOD("load_friends", "player_ids"), &GameCenter::load_friends, DEFVAL(PackedStringArray()));
	ClassDB::bind_method(D_METHOD("show_dashboard", "page"), &GameCenter::show_dashboard, DEFVAL(DASHBOARD_HOME));
	ClassDB::bind_method(D_METHOD("show_player_profile", "player_id"), &GameCenter::show_player_profile);
	ClassDB::bind_method(D_METHOD("set_access_point_active", "active"), &GameCenter::set_access_point_active);
	ClassDB::bind_method(D_METHOD("is_access_point_active"), &GameCenter::is_access_point_active);
	ClassDB::bind_method(D_METHOD("is_access_point_visible"), &GameCenter::is_access_point_visible);
	ClassDB::bind_method(D_METHOD("set_access_point_location", "location"), &GameCenter::set_access_point_location);
	ClassDB::bind_method(D_METHOD("get_access_point_location"), &GameCenter::get_access_point_location);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "access_point_active"), "set_access_point_active", "is_access_point_active");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "access_point_location", PROPERTY_HINT_ENUM, "Top Leading,Top Trailing,Bottom Leading,Bottom Trailing"), "set_access_point_location", "get_access_point_location");
	ClassDB::bind_method(D_METHOD("invite_friend", "player_id", "player_group", "max_players"), &GameCenter::invite_friend);
	ClassDB::bind_method(D_METHOD("start_party", "activity_id", "party_code"), &GameCenter::start_party);
	ClassDB::bind_method(D_METHOD("end_party"), &GameCenter::end_party);

	ADD_SIGNAL(MethodInfo("authentication_changed"));
	ADD_SIGNAL(MethodInfo("invite_accepted", PropertyInfo(Variant::INT, "player_group")));
	ADD_SIGNAL(MethodInfo("party_joined", PropertyInfo(Variant::STRING, "party_code")));
	ADD_SIGNAL(MethodInfo("match_invite_accepted", PropertyInfo(Variant::STRING, "sender_id")));

	BIND_ENUM_CONSTANT(FRIENDS_NOT_DETERMINED);
	BIND_ENUM_CONSTANT(FRIENDS_RESTRICTED);
	BIND_ENUM_CONSTANT(FRIENDS_DENIED);
	BIND_ENUM_CONSTANT(FRIENDS_AUTHORIZED);
	BIND_ENUM_CONSTANT(ACCESS_POINT_TOP_LEADING);
	BIND_ENUM_CONSTANT(ACCESS_POINT_TOP_TRAILING);
	BIND_ENUM_CONSTANT(ACCESS_POINT_BOTTOM_LEADING);
	BIND_ENUM_CONSTANT(ACCESS_POINT_BOTTOM_TRAILING);
	BIND_ENUM_CONSTANT(DASHBOARD_HOME);
	BIND_ENUM_CONSTANT(DASHBOARD_PROFILE);
	BIND_ENUM_CONSTANT(DASHBOARD_FRIENDS);
	BIND_ENUM_CONSTANT(DASHBOARD_CHALLENGES);
	BIND_ENUM_CONSTANT(DASHBOARD_ADD_FRIENDS);
	BIND_ENUM_CONSTANT(TIME_TODAY);
	BIND_ENUM_CONSTANT(TIME_WEEK);
	BIND_ENUM_CONSTANT(TIME_ALL_TIME);
	BIND_ENUM_CONSTANT(SCOPE_GLOBAL);
	BIND_ENUM_CONSTANT(SCOPE_FRIENDS);
	BIND_ENUM_CONSTANT(SCOPE_AROUND_PLAYER);
}
