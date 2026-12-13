# Steam

Purr includes [GodotSteam](https://godotsteam.com), so the `Steam` singleton is there in every project, and Purr adds Steam's library to desktop exports. Set the game's App ID in Project Settings under `steam/initialization/app_data/app_id`.

Use [GodotSteam](https://godotsteam.com) directly for achievements, leaderboards, lobbies, the overlay and DLC. Use `SteamMultiplayerPeer` with Godot multiplayer. The project in `samples/steam` shows initialisation and the overlay.

Enable Steam Cloud in Steamworks and allocate space for the game's [saves](../api/saves.md) and profiles. Use GodotSteam’s automatic initialisation or start Steamworks before using saves. Selecting `steam` explicitly in `saves/backend` lets Purr initialise it on demand. Check `Steam.get_steam_init_result()` before initialising it yourself. Steam handles synchronisation between computers outside the game.

Keep Steam running to try the game from the editor. Valve's test App ID `480` can be used before you have your own ID. Other games share it, so use your own App ID for testing cloud saves.
