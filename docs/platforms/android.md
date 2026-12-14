# Android

On Android, Purr signs players in with Google Play Games, can keep their saves in Play Games' saved games and sells through Google Play.

## Play Games

Play Games is off until the game sets `play_games/app_id` to its application ID: the number the Play Console shows under Play Games Services for the game. Then:

1. In the Play Console, set up Play Games Services for the game, with its credentials, and add achievements and leaderboards.
2. In the Android export preset, turn on Gradle Build > Use Gradle Build. Purr adds Play Games to the build: its plugin, Google's SDK and the application ID. Play Games isn't in exports without the Gradle build, and the export warns about it.

Use [PlayGames](../reference/PlayGames.md) with the identifiers from the Play Console. Pass `false` to authenticate silently. Call `PlayGames.load_friends()` when the player wants to share friends.

```gdscript
var result = await PlayGames.authenticate()
if result.ok:
    PlayGames.increment_achievement("achievement_id", 1)
```

## Saved games

Turn on saved games in the Play Console and set `play_games/saved_games` in Project Settings. [Saves](../api/saves.md) tries silent authentication. Offer sign-in with `PlayGames.authenticate()` if the player needs to interact, then call `Saves.sync()`.

Purr compares the local save with the revision returned by Play Games. If Play Games itself has multiple versions of a snapshot, the Android plugin asks it to select the most recently modified one. Only differences still visible to Purr can trigger [a save conflict](../api/saves.md#two-devices-two-saves).

## Google Play Billing

Enable `google_play/billing` and Gradle Build > Use Gradle Build. Create one-time products in the Play Console. Connect [GooglePlayStore](../reference/GooglePlayStore.md)'s `changed` signal, then call `GooglePlayStore.load_products(["expansion"])`. Use `get_price()` to display the price and `owns()` to check access. Await `GooglePlayStore.purchase("expansion")` from the buy button. The plugin acknowledges purchases.

To test purchases, add a licence tester in the Play Console and install the game from a testing track.
