#pragma once

// Shared between GameCenter and GameCenterMultiplayerPeer (Objective-C++ only).

#import <GameKit/GameKit.h>
#if defined(MACOS_ENABLED)
#import <AppKit/AppKit.h>
typedef NSViewController GameCenterViewController;
#else
#import <UIKit/UIKit.h>
typedef UIViewController GameCenterViewController;
#endif

#include "core/string/ustring.h"
#include "game_center_rules.h"

String game_center_string(NSString *p_string);
NSString *game_center_ns_string(const String &p_string);

// Shows one of Game Center's screens over the game, and closes it.
Error game_center_present(GameCenterViewController *p_controller);
void game_center_dismiss(GameCenterViewController *p_controller);

// The last invite to a Game Center match the player accepted without a group handler, handed over once.
GKInvite *game_center_take_invite();

// A friend from GameCenter.load_friends(), by their gamePlayerID, for inviting them.
GKPlayer *game_center_friend(const String &p_player_id);

// The game activity under way (GameCenter.start_party, or a match found by party code), ended
// when another starts.
void game_center_set_party(id p_activity);

id game_center_current_activity();

// Both native matchmakers may raise NSInvalidArgumentException when a
// restriction prevents a requested mode. Never let that cross into GDScript.
inline Error game_center_set_matchmaking_mode(id p_controller, int p_mode) {
	if (p_mode == 0) {
		return OK;
	}
	if (p_mode < 0 || p_mode > 3) {
		return ERR_INVALID_PARAMETER;
	}
	@try {
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			[p_controller setMatchmakingMode:(GKMatchmakingMode)p_mode];
		} else if ([p_controller isKindOfClass:GKMatchmakerViewController.class] && p_mode != 3) {
			((GKMatchmakerViewController *)p_controller).matchmakingMode = (GKMatchmakingMode)p_mode;
		} else {
			return ERR_UNAVAILABLE;
		}
	} @catch (NSException *exception) {
		return ERR_UNAUTHORIZED;
	}
	return OK;
}
