# Android

On Android, Purr signs players in with Google Play Games, can keep their saves in Play Games' saved games and sells through Google Play.

## Play Games

Play Games is off until the game sets `play_games/app_id` to its application ID: the number the Play Console shows under Play Games Services for the game. Then:

1. In the Play Console, set up Play Games Services for the game, with its credentials, and add achievements and leaderboards.
2. In the Android export preset, turn on Gradle Build > Use Gradle Build. Purr adds Play Games to the build: its plugin, Google's SDK and the application ID. Play Games isn't in exports without the Gradle build, and the export warns about it.

## Sign in and submit a score

Use the identifiers from the Play Console. Sign in silently at startup with `PlayGames.authenticate(false)`. If that fails, show a sign-in button. Call `PlayGames.authenticate()` from the button so Play Games can ask the player to sign in.

```gdscript
func finish_level(points: int) -> void:
    var login: Dictionary = await PlayGames.authenticate(false)
    if not login.ok:
        push_warning(login.error)
        return
    PlayGames.unlock_achievement("first_steps")
    PlayGames.increment_achievement("levels_completed", 1)
    PlayGames.submit_score("high_scores", points)


func show_scores() -> void:
    var result: Dictionary = await PlayGames.get_scores("high_scores")
    if result.ok:
        for entry in result.scores:
            print(entry.rank, " ", entry.name, " ", entry.score)
```

Use `increment_achievement()` only for incremental achievements. Play Games queues submissions, so a new score may take time to appear. Call [PlayGames.load_friends()](../reference/PlayGames.md#loadfriends) when the player opens the friends list. If they decline access, let them continue without sharing friends.

## Saved games

Turn on saved games in the Play Console and set `play_games/saved_games` in Project Settings. [Saves](../api/saves.md) tries silent authentication. Offer sign-in with `PlayGames.authenticate()` if the player needs to interact, then call `Saves.sync()`.

Purr compares the local save with the revision returned by Play Games. If Play Games itself has multiple versions of a snapshot, the Android plugin asks it to select the most recently modified one. Only differences still visible to Purr can trigger [a save conflict](../api/saves.md#two-devices-two-saves).

## Check sign-in and recovery

Install a signed build on a test device. If sign-in fails, check the package name, signing certificate and tester account against the Play Console configuration.

Save a slot, wait for `Saves.sync_finished` and check that `Saves.has_pending_uploads()` is false. On a second device, sign in with the same account and [wait for the first restore](../api/saves.md#the-first-load) before reading the slot. Try launching offline and retrying after reconnecting.

## Google Play Billing

Enable `google_play/billing` and Gradle Build > Use Gradle Build. Create one-time products in the Play Console. Connect [GooglePlayStore](../reference/GooglePlayStore.md)'s `changed` signal, then call `GooglePlayStore.load_products(["expansion"])`. Use `get_price()` to display the price and `owns()` to check access. Await `GooglePlayStore.purchase("expansion")` from the buy button. The plugin acknowledges purchases.

To test purchases, add a licence tester in the Play Console and install the game from a testing track.
