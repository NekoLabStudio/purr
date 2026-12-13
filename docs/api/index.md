# Saves and local players

A game can save from its first frame. [Saves](saves.md) writes the primary player's progress to the device. [LocalPlayers](local-players.md) gives each remembered guest a separate set of slots. Configure the platform's cloud once and both use it.

| Platform | Cloud setup | Other platform features |
|---|---|---|
| [Steam](../platforms/steam.md) | Enable Steam Cloud in Steamworks and set the App ID | GodotSteam and SteamMultiplayerPeer |
| [Apple](../platforms/apple.md) | Set the iCloud container and sign the app | GameCenter, GameCenterMultiplayerPeer and AppStore |
| [Android](../platforms/android.md) | Enable saved games in Play Games and Project Settings | PlayGames and GooglePlayStore |

Players can resume on another device using the same platform account and cloud storage. A game using the same iCloud container on iPhone and [Apple TV](../platforms/apple-tv.md) can share progress between them. Each platform holds its own copy.
