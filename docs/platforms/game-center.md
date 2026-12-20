# Game Center multiplayer

Use [GameCenterMultiplayerPeer](../reference/GameCenterMultiplayerPeer.md) to play a real-time match on macOS, iOS, iPadOS, tvOS or visionOS. Game Center connects the players. Your game chooses a host and sends game state through Godot multiplayer.

## Start a two-player match

[Enable Game Center](apple.md#game-center) and sign the app with the game's bundle ID. Start with `samples/game_center` to check sign-in. Run `samples/real_time` for a two-player invitation, matchmaking and a reliable wave RPC. For a match, attach this script to a `Node` in a new scene with a `Button` named `FindMatch`. Set its text to **Find match**.

```gdscript
extends Node

var peer := GameCenterMultiplayerPeer.new()
var searching := false


func _ready() -> void:
    $FindMatch.disabled = true
    GameCenter.match_invite_accepted.connect(_accepted)
    peer.match_started.connect(_started)
    peer.match_failed.connect(_failed)
    peer.player_disconnected.connect(_left)
    $FindMatch.pressed.connect(_find)
    var login: Dictionary = await GameCenter.authenticate()
    if not login.ok:
        push_warning(login.error)
        return
    $FindMatch.disabled = searching


func _find() -> void:
    _check_request(peer.find_match(2, 2))


func _accepted(_sender_id: String) -> void:
    _check_request(peer.accept_invite())


func _check_request(error: Error) -> void:
    searching = error == OK
    $FindMatch.disabled = searching
    if error != OK:
        push_warning(error_string(error))


func _failed(error: String, message: String) -> void:
    searching = false
    $FindMatch.disabled = false
    push_warning("%s: %s" % [error, message])


func _started() -> void:
    var players := peer.get_player_ids()
    players.append(peer.get_local_player_id())
    players.sort()
    peer.set_host(players[0])
    multiplayer.multiplayer_peer = peer
    print("My peer ID is ", multiplayer.get_unique_id())


func _left(_player_id: String) -> void:
    multiplayer.multiplayer_peer = OfflineMultiplayerPeer.new()
    peer.close()
    searching = false
    $FindMatch.disabled = false
```

The immediate return value tells you whether Game Center could start the request. Wait for `match_started` or `match_failed` for the outcome. Call `peer.cancel_matchmaking()` if the player stops searching. Wait for that search to finish or cancel it before starting another. Changing accounts during matchmaking emits `match_failed` with `unauthorized`. Call `peer.close()` before starting a different match on the same peer. You can send a welcome packet directly from the `peer_connected` handler.

Both devices need to choose the same host. In this fixed two-player match, each device adds its own ID to the list of other players and sorts the result. The first ID becomes peer 1. If you change hosts, call `set_host()` on each device and reassign the peer to Godot. Peer IDs can change, so keep persistent player data under Game Center player IDs.

## Invite friends

To open Apple's invitation screen, replace the call inside `_find()` with `_check_request(peer.invite(2))`. For a custom picker, [request access to friends](apple.md#game-center) and pass a friend's returned `id` to `peer.invite_player(id, 2)`.

Connect `GameCenter.match_invite_accepted` before authenticating so the game can handle an invitation that opened it. The signal supplies the sender's ID. The peer takes the pending invitation with `accept_invite()`.

For games that allow late joins, keep the original host and send the current game state to each new player. The example ends the match when the other player leaves.

## Join with a party code

On system version 26 or later, configure a game activity with party codes in App Store Connect. Have each player call `peer.find_party_match(activity_id, party_code)` with the same activity and code. Handle `ERR_UNAVAILABLE` by offering ordinary matchmaking on older systems.

## Test on two devices

1. Sign in with different Game Center accounts on two signed builds of the same game.
2. Choose **Find match** on both devices. Check that one prints peer ID 1 and the other prints a different ID.
3. Close one game. Check that the other returns to the match menu.
4. Try the invitation version. Accept once with the game open and once with it closed. Check that both routes reach the same scene.
