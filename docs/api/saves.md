# Saves

```gdscript
Saves.save("journey", {"position": position}, {"chapter": 4})
var journey = Saves.load("journey")
```

Each write replaces a local slot immediately. The result is true if the local write succeeded. The summary travels with the data. Use 1 to 64 lowercase letters, digits, hyphens or underscores for the slot name. Use values Godot can serialise without objects. An absent slot loads as `null`. Use `Saves.has()` to distinguish it from a stored `null`.

## Where saves go

In Project Settings, `saves/backend` defaults to `automatic`. An initialised [Steam](../platforms/steam.md) client takes priority, followed by a configured [iCloud](../platforms/apple.md#icloud-saves) container or [Play Games](../platforms/android.md#saved-games) saved games. Otherwise the game uses local storage. Choose `steam`, `icloud`, `play_games` or `local` to restrict the choice. Changing backend or account selects a separate cache.

Purr syncs on startup, after writes, on returning to the game and periodically while it runs. If a transfer fails, changes stay pending for retry. `Saves.has_pending_uploads()` covers profiles and their saves too. On Steam, acknowledgement means Steam accepted the file locally. Steam handles the network transfer.

## The first load

On a new device, wait for the first sync before offering an empty slot. This is especially important on [Apple TV](../platforms/apple-tv.md), where local files can disappear.

```gdscript
func open_saves() -> void:
    if not Saves.is_ready():
        Saves.sync()
        await Saves.sync_finished
    if not Saves.is_ready():
        show_retry_or_offline_play()
        return
    show_slots(Saves.get_slots())
```

A failed attempt leaves cached saves available. If a guest’s progress arrives before the profile, the first restore stays incomplete until a retry finds the profile. A signed-out player has a separate cache. Wait for the intended platform identity before creating progress that should follow that account. Listen for `LocalPlayers.player_changed` and reacquire player references when the account changes.

## Two devices, two saves

If both devices edited the same slot, Purr keeps the local copy and emits `Saves.conflict(slot, local_summary, remote_summary)`. Show both summaries. Call `Saves.resolve_conflict(slot, true)` to keep this device's progress or pass `false` to take the cloud copy. Each remembered player's [PlayerSaves](../reference/PlayerSaves.md) has the same signal and method.

## Preferences

List portable [Options](../modules/options.md) keys in `saves/synced_options`, for example `game/subtitles`. Display options stay local. With cloud saves, `saves/sync_controls` also keeps the default bindings and [profile bindings](local-players.md) in sync. Controller assignments stay on the device. Reserve the slots `purr_options` and `purr_controls` for these preferences.
