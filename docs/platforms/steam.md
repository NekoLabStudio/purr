# Steam

Purr uses [GodotSteam](https://godotsteam.com) on macOS, Windows and Linux. To use it, download the Steamworks SDK from [Steamworks](https://partner.steamgames.com/downloads/list). Keep it outside the game project.

## Set up the SDK

1. In Editor Settings, set `platforms/steam/sdk_path` to the extracted archive directory, its `sdk` folder or its `redistributable_bin` folder. Keep `Readme.txt` in the SDK. Purr reads the version from the first release heading. For command-line launches or exports you can set `STEAMWORKS_SDK_PATH` instead.
2. In Project Settings, set `steam/initialization/app_data/app_id` to the game's App ID.
3. Enable `platforms/steam` in each desktop export preset that needs Steam. Purr copies the corresponding Steam API library from your SDK. All presets start with this option off.

Editor Settings shows the installed version and the minimum this editor was built with. Use that version or newer. The export preset checks the template's minimum and the runtime file for its target. Keep the SDK files together. Purr checks the package version at export and verifies the required Steam API functions when loading the library. Replacing just the library can cause a mismatch.

The editor and templates ship without Valve's runtime. When you run a game from the editor it loads the library from the selected directory. Check the initialisation result before using Steam. Custom [builds](../start/building.md) compiled without Valve's headers omit the `Steam` singleton entirely.

## Check initialisation

In Project Settings enable `steam/initialization/processes/initialize_on_startup` and `steam/initialization/processes/embed_callbacks`. The second setting lets GodotSteam process callbacks for you. Start Steam before running the game.

```gdscript
func _ready() -> void:
    var result: Dictionary = Steam.get_steam_init_result()
    if result.get("status") != Steam.STEAM_API_INIT_RESULT_OK:
        push_warning(result.get("verbal", "Steam is unavailable"))
        return
    print(Steam.getPersonaName())
    Steam.join_requested.connect(_join_requested)


func _join_requested(lobby_id: int, _friend_id: int) -> void:
    Steam.joinLobby(lobby_id)
```

If initialisation fails, check the SDK path, App ID and Steam client. For an exported game, check that the preset includes Steam and the game directory contains the Steam API library.

## Achievements

Create and publish an achievement in Steamworks. When a signed-in player earns it, pass the achievement's API name to [GodotSteam](https://godotsteam.com).

```gdscript
func unlock_first_steps() -> void:
    if not Steam.setAchievement("FIRST_STEPS") or not Steam.storeStats():
        push_warning("Steam could not submit the achievement")
```

## Invite friends and connect peers

Open `samples/steam` for a two-player lobby. The host calls `Steam.createLobby(Steam.LOBBY_TYPE_FRIENDS_ONLY, 2)`. On a successful `lobby_created` callback, open the invitation screen with `Steam.activateGameOverlayInviteDialog(lobby_id)`.

The guest joins through `join_requested`. Wait for a successful `lobby_joined` callback before connecting. Lobby membership alone doesn't send Godot multiplayer packets. On each device, call this function once the player is in the lobby.

```gdscript
func connect_lobby(lobby_id: int) -> void:
    var peer := SteamMultiplayerPeer.new()
    var host := Steam.getLobbyOwner(lobby_id) == Steam.getSteamID()
    var error := peer.host_with_lobby(lobby_id) if host else peer.connect_to_lobby(lobby_id)
    if error == OK:
        multiplayer.multiplayer_peer = peer
    else:
        push_warning(error_string(error))
```

Test with two Steam accounts on separate computers. Start the host first and check that the guest receives the invitation, joins the lobby and connects to the host.

## Steam Cloud

Enable Steam Cloud in Steamworks and allocate space for the game's [saves](../api/saves.md) and profiles. Use GodotSteam’s automatic initialisation or start Steamworks before using saves. Selecting `steam` explicitly in `saves/backend` lets Purr initialise it on demand. Check `Steam.get_steam_init_result()` before initialising it yourself. Steam handles synchronisation between computers outside the game.

Keep Steam running to try the game from the editor. Valve's test App ID `480` can be used before you have your own ID. Other games share it, so use your own App ID for testing cloud saves.
