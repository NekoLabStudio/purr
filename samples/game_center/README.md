# Game Center

Use signed macOS, iOS, iPadOS, visionOS or tvOS builds. Enable Game Center for the bundle ID, enable the export entitlement and configure a test achievement and leaderboard in App Store Connect. Replace the IDs at the top of `main.gd`. Use test accounts. No permission is needed to read the current friends authorisation status. Loading the actual list can prompt the player.

1. Start signed out, cancel the prompt and check that no report is submitted. Sign in using system settings. Verify the dashboard, photo, achievement and score controls with a controller and the system remote where available.
2. Switch players while the photo is loading. Confirm the old avatar disappears and the new ranking belongs to the new player. Test a restricted player and check multiplayer availability.
3. Unlock the achievement offline while authenticated, restart, reconnect and press **Sync saved achievement**. The sample saves a permanent unlock in a slot scoped to a hash of the player ID. In your own game, compare `get_achievements()` with your save and use `sync_achievements()` for missed progress. Preserve the game-scoped player ID with that save. Never replay another player's progress. Avoid retaining friends' identifiers and photos after authorisation changes.
4. Try classic and recurring boards. Check ranks at a page boundary, local rank when unranked, the preceding recurrence and the formatted score. Avoid sending personally identifying information in score context.
5. In an unsigned macOS editor run `purr --headless --path samples/game_center -s test.gd`. This checks unavailable-service errors and peer options without authenticating or resetting progress.

For a game that already saves an achievement dictionary per player, reconcile after authenticating and restoring the correct save.

```gdscript
func reconcile(player_id: String, earned: Dictionary) -> bool:
    var result: Dictionary = await GameCenter.sync_achievements(player_id, earned)
    return result.ok
```

For a live match, choose one participant to request the best host. Share the result with everyone and wait for agreement before calling `set_host()`. Two-player matches can opt into system reinvitation. GameKit may decline to reconnect.

```gdscript
func request_host(peer: GameCenterMultiplayerPeer) -> Error:
    peer.reinvite_disconnected_player = true
    peer.best_host_selected.connect(func(player_id: String):
        if not player_id.is_empty():
            peer.send_message("host suggestion " + player_id)
    , CONNECT_ONE_SHOT)
    return peer.choose_best_host()
```

## Activities and matchmaking

Configure an activity in App Store Connect with party codes enabled. On OS 26 or later, connect before authentication to receive requests from the Games app. Retain the peer until the match ends. Have one player start an activity with a valid party code and invite another player with its party URL. Both players can then match through the active activity.

```gdscript
var peer := GameCenterMultiplayerPeer.new()

func connect_activity_handler() -> void:
    GameCenter.activity_requested.connect(join_party)

func join_party(activity: Dictionary) -> void:
    if activity.party_code.is_empty():
        return
    var error := peer.find_activity_match()
    if error != OK:
        push_warning(error_string(error))
```

For standard matchmaking, call `peer.show_matchmaker(2, 4)`. Keep the player group at zero if your game also handles `GameCenter.invite_accepted` for lobby invitations. Check cancellation, invitations and automatic matching with two signed-in accounts.

Test achievement reconciliation and request validation without Game Center from the repository root.

```sh
clang++ -std=c++17 -Wall -Wextra -Werror modules/game_center/tests/rules.cpp -o /tmp/purr-game-center-tests
/tmp/purr-game-center-tests
```
