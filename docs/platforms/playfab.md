# PlayFab

[PlayFab](../reference/PlayFab.md) connects a game to a PlayFab title over HTTPS. The built-in client covers player identity, data, progression, Economy v2, CloudScript, events, matchmaking, lobbies and server requests. [Party](#party-on-windows) is optional and needs two Windows libraries.

## Sign in

Create a title in [Game Manager](https://developer.playfab.com/), configure the login providers you use and set `playfab/title_id` in Project Settings. Use the hexadecimal title ID. Never put a developer secret key in a game. Check the title's client permissions before allowing players to write scores or change inventory. Have trusted server code validate rewards and purchases.

Purr enables internet permission for Android and outgoing network access for sandboxed macOS exports with a title ID. Check custom entitlements yourself. No PlayFab SDK is needed for HTTPS requests.

For [Steam](steam.md), configure the Steam app in Game Manager. Start Steam and enable callbacks. Pass true to allow creating a player when the credential is new.

```gdscript
func start_session() -> void:
    var login: Dictionary = await PlayFab.sign_in_with_steam(true)
    if not login.ok:
        push_warning(login.message)
        return
    var config: Dictionary = await PlayFab.get_title_data(["season"])
    if config.ok:
        print(config.data.get("Data", {}).get("season", "default"))
```

For other providers, call `await PlayFab.sign_in(provider, credential, create_account)`. The last argument defaults to false.

| Provider | Credential |
| --- | --- |
| `PlayFab.APPLE` | `identity_token.get_string_from_utf8()` from a successful Sign in with Apple authorisation |
| `PlayFab.GOOGLE_PLAY_GAMES` | A fresh `code` from `PlayGames.request_server_auth_code()` for the configured OAuth client |
| `PlayFab.STEAM` | A hexadecimal Steam Web API ticket for `AzurePlayFab` |
| `PlayFab.CUSTOM_ID` | A private, unpredictable identifier. [Anonymous account creation](https://learn.microsoft.com/en-us/gaming/playfab/identity/player-identity/platform-specific-authentication/anonymous-login) can be disabled on the title |

To let the same player use another platform, call `await PlayFab.link_account(provider, credential)` while signed in. This never forces a link away from another player. Obtain a new credential for each request. Keep credentials and invitations out of logs.

One player is active at a time. Sessions live in memory. On `authentication_expired`, obtain fresh credentials for the same player. Call `PlayFab.sign_out()` before switching users. This closes Party, discards queued events and invalidates outstanding responses. Requests already sent may have completed on the service. Check the result before retrying purchases or server requests.

## Cloud saves

Set `saves/backend` to `playfab` explicitly. Automatic selection stays unchanged. Sign in before saving. While signed out, saves return false and `Saves.is_ready()` stays false. After sign-in, wait for the first successful sync or handle a conflict before starting a new game. Listen for `LocalPlayers.player_changed` to clear the previous player's in-memory game state.

[Saves](../api/saves.md) keeps separate local caches by title and PlayFab ID. A network outage or session expiry keeps the active player's local saves available. After restarting the app, sign in again to select that cache. Guest profiles belong to the primary player.

Purr reserves one [entity object](https://learn.microsoft.com/en-us/gaming/playfab/live-service-management/game-configuration/entities/entity-objects) named `PurrSaves` for all slots, guest profiles and synced preferences. Use small saves. The combined base64 payload and metadata must fit the title's object limits. A rejected write stays pending locally. Purr checks the profile version on upload and compares individual slot revisions on retry. Use `Saves.conflict` and `Saves.resolve_conflict()` for competing edits.

## Call game services

Service methods use the field names from the [PlayFab REST API](https://learn.microsoft.com/en-us/rest/api/playfab/). Await the result, check `ok` and read the response from `data`. Failures include `error` and `message` and can include `service_error` and `retry_after`. Check `data.Error` for failures inside a CloudScript function.

```gdscript
var scores: Dictionary = await PlayFab.get_leaderboard({
    "LeaderboardName": "season", "StartingPosition": 1, "PageSize": 10
})
if scores.ok:
    print(scores.data.get("Rankings", []))
```

- Use `get_user_data()` and `update_user_data()` for game-defined player fields. Use `get_statistics()` and `update_statistics()` for progression.
- Use `get_friends_list()`, `add_friend()` and `remove_friend()` with PlayFab IDs. Multiplayer uses title player entity IDs instead.
- Use `search_items()` and `get_inventory_items()` for the catalogue and balances. Supply an idempotency ID for inventory mutations and reuse it only when retrying the same operation.
- Use `execute_cloud_script()` for classic CloudScript or `execute_function()` for a registered Azure function.
- Telemetry is off by default. Enable `playfab/telemetry_enabled` after obtaining any necessary consent. Use `write_event()` for immediate telemetry or `queue_event()` to batch up to 100 entries. Batches flush after ten seconds or at `playfab/event_batch_size` (default 10). Observe `events_flushed` for automatic sends. Await `flush_events()` before signing out. Failed batches are discarded. Use `write_events()` for PlayStream.

## Matchmaking and lobbies

Configure a matchmaking queue, then call `create_matchmaking_ticket()` with `QueueName` and `GiveUpAfterSeconds`. Poll `get_matchmaking_ticket()` with the queue name and returned `TicketId`, respecting rate limits. Cancel unwanted tickets. On a match, call `get_match()` with `QueueName` and `MatchId`.

Prefer matchmaking or trusted server code for dedicated server allocation. Direct `request_multiplayer_server()` requires [client allocation](https://learn.microsoft.com/en-us/gaming/playfab/multiplayer/servers/allocating-game-servers-and-configuring-vs-debugging-tools) and can incur hosting charges.

```gdscript
var lobby: Dictionary = await PlayFab.create_lobby({
    "MaxPlayers": 4, "AccessPolicy": "Private"
})
if lobby.ok:
    var snapshot: Dictionary = await PlayFab.get_lobby({"LobbyId": lobby.data.LobbyId})
```

Purr creates REST lobbies with `UseConnections` false and owner migration disabled. Use `get_lobby()` to poll for updates. There are no push notifications or automatic disconnect handling. Share the connection string privately, join with `join_lobby({"ConnectionString": value})` and call `leave_lobby({"LobbyId": id})` before signing out.

## Party on Windows

The optional [PlayFabMultiplayerPeer](../reference/PlayFabMultiplayerPeer.md) uses Party for relayed game packets, text chat and optional voice on Windows x86_64. Enable Party on the title. The adapter requires Microsoft's [Windows Party package](https://www.nuget.org/packages/Microsoft.PlayFab.PlayFabParty.Cpp.Windows/1.10.27) and an active PlayFab account. Check Microsoft's terms before redistribution.

Purr includes its adapter, `purr_party.dll`, with the Windows editor and Windows export templates. You supply Microsoft's `PartyWin.dll`. The editor and exported games load these libraries only when starting a Party network.

1. Install the matching Windows templates, including when exporting from macOS or Linux. Extract Microsoft's NuGet package outside the game project.
2. Set Editor Settings > `platforms/playfab/party_path` or `PLAYFAB_PARTY_PATH` to the absolute path of the extracted package or the directory containing the x64 `PartyWin.dll`. Enable `platforms/playfab_party` on the Windows preset. Purr copies both libraries beside the exported executable.
3. After login, create a host or join an existing network. Assign the peer to start polling. Handle connection failure and disconnection. Only one Party peer can be active.

```gdscript
func host() -> void:
    var peer := PlayFabMultiplayerPeer.new()
    peer.invitation_ready.connect(share_privately)
    if peer.create_host(4) == OK:
        multiplayer.multiplayer_peer = peer

func join_host(host_entity_id: String, descriptor: String, invitation: String) -> void:
    var peer := PlayFabMultiplayerPeer.new()
    if peer.join(host_entity_id, descriptor, invitation) == OK:
        multiplayer.multiplayer_peer = peer
```

Implement `share_privately(descriptor, invitation)` to send those strings and the host's `PlayFab.entity_id` to authorised players. The host is peer 1. A lobby and a Party network have separate membership. Treat the invitation as a credential. Closing the host ends the game session.

Only accepted peers can exchange chat. Disconnecting a peer revokes local chat permissions. Use `send_text()` and `text_received` for chat. Pass true as the last argument to `create_host()` or `join()` only after the player opts into voice. The default audio devices are used and the microphone starts muted. Call `set_microphone_muted(false)` to transmit. Handle `audio_failed` and provide mute controls.

### Building from source

To build the adapter yourself, run `python modules/purr/party/build.py OUTPUT_DIRECTORY` in an x64 Visual Studio developer prompt from the Purr source root. This fetches the pinned SDK and verifies its checksum. For an offline build, insert the extracted package directory before the output directory. For a cross-build, append `--compiler x86_64-w64-mingw32-g++`. Put the resulting `purr_party.dll` beside the Windows editor and any custom Windows templates. Rebuild the adapter when updating the engine.
