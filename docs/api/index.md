# Saves and local players

[Saves](saves.md) writes the primary player's progress to the device. [LocalPlayers](local-players.md) gives each remembered guest separate save slots. When you configure cloud storage, Purr syncs both in the background.

Before offering a new game or an empty profile picker, [check that the first restore has finished](saves.md#the-first-load). An empty cache can mean the game is still downloading the player's progress.

| Platform | Cloud setup | Other platform features |
|---|---|---|
| [Steam](../platforms/steam.md) | Supply the Steamworks SDK, set the App ID and enable Steam Cloud | GodotSteam and SteamMultiplayerPeer |
| [Apple](../platforms/apple.md) | Set the iCloud container and sign the app | GameCenter, GameCenterMultiplayerPeer and AppStore |
| [Android](../platforms/android.md) | Enable saved games in Play Games and Project Settings | PlayGames and GooglePlayStore |

Players can resume on another device using the same platform account and cloud storage. A game using the same iCloud container on iPhone and [Apple TV](../platforms/apple-tv.md) can share progress between them. Each platform holds its own copy.
