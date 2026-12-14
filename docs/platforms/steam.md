# Steam

Purr uses [GodotSteam](https://godotsteam.com) on macOS, Windows and Linux. To use it, download Steamworks SDK 1.65 from [Steamworks](https://partner.steamgames.com/downloads/list). Keep it outside the game project.

1. In Editor Settings, set `platforms/steam/sdk_path` to the absolute path of the directory containing `redistributable_bin`. For command-line launches or exports you can set `STEAMWORKS_SDK_PATH` instead.
2. In Project Settings, set `steam/initialization/app_data/app_id` to the game's App ID.
3. Enable `platforms/steam` in each desktop export preset that needs Steam. Purr copies the corresponding Steam API library from your SDK. All presets start with this option off.

The editor and templates ship without Valve's runtime. When you run a game from the editor it loads the library from the selected directory. Check the initialisation result before using Steam. Custom [builds](../start/building.md) compiled without Valve's headers omit the `Steam` singleton entirely.

Use [GodotSteam](https://godotsteam.com) directly for achievements, leaderboards, lobbies, the overlay and DLC. Use `SteamMultiplayerPeer` with Godot multiplayer. The project in `samples/steam` shows initialisation and the overlay.

Enable Steam Cloud in Steamworks and allocate space for the game's [saves](../api/saves.md) and profiles. Use GodotSteam’s automatic initialisation or start Steamworks before using saves. Selecting `steam` explicitly in `saves/backend` lets Purr initialise it on demand. Check `Steam.get_steam_init_result()` before initialising it yourself. Steam handles synchronisation between computers outside the game.

Keep Steam running to try the game from the editor. Valve's test App ID `480` can be used before you have your own ID. Other games share it, so use your own App ID for testing cloud saves.
