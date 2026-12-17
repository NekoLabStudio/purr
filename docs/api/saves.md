# Saves

A save slot holds one player's progress. Each write replaces the local copy immediately. With cloud storage, wait for the first restore before deciding whether to create a new save.

```gdscript
func save_journey(position: Vector3, chapter: int) -> bool:
    return Saves.save("journey", {"position": position}, {"chapter": chapter})
```

A return value of `true` means the local write succeeded. The summary travels with the save. Use 1 to 64 lowercase letters, digits, hyphens or underscores for the slot name. Use values Godot can serialise without objects.

Read a slot with `Saves.load("journey")`. An absent slot loads as `null`. Use `Saves.has("journey")` to distinguish it from a stored `null`.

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

If the first restore fails, let the player retry by calling `open_saves()` again. Cached saves remain available offline. On [Apple TV](../platforms/apple-tv.md), the system can clear that cache. If a guest's progress arrives before their profile, a later sync must retrieve the profile before the restore can finish.

## Switching accounts

A signed-out player has a separate cache. Wait for the intended platform identity before creating progress that should follow that account. When `LocalPlayers.player_changed` fires, close the previous player's menus, discard references to their profiles and saves, then run the first-load check again.

## Two devices, two saves

When two devices edit the same slot, Purr keeps the local copy until the player chooses. Show both summaries. For the [coin game](../start/first-game.md), add a `ConfirmationDialog` named `ChooseSave`. Add these lines at the start of the existing `_ready()` function.

```gdscript
    Saves.conflict.connect(_choose_save)
    $ChooseSave.add_button("Use cloud", true, "cloud")
    $ChooseSave.confirmed.connect(_resolve.bind(true))
    $ChooseSave.custom_action.connect(func(action):
        if action == &"cloud":
            _resolve(false))
```

Add these functions to the same script. Cancel leaves the conflict unresolved. Only the two explicit choices replace a save.

```gdscript
func _choose_save(slot: String, local: Dictionary, remote: Dictionary) -> void:
    if slot != "main":
        return
    $ChooseSave.ok_button_text = "Keep this device"
    $ChooseSave.dialog_text = "Coins on this device: %d. In the cloud: %d." % [
        local.get("coins", 0), remote.get("coins", 0)]
    $ChooseSave.popup_centered()


func _resolve(keep_local: bool) -> void:
    $ChooseSave.hide()
    Saves.resolve_conflict("main", keep_local)
    coins = Saves.load("main").get("coins", 0)
    $Label.text = "Coins: %d" % coins
```

For games with several slots, queue the conflicts and pass the selected slot name to `resolve_conflict()`. Each remembered player's [PlayerSaves](../reference/PlayerSaves.md) has the same signal and method.

## Preferences

List portable [Options](../modules/options.md) keys in `saves/synced_options`, for example `game/subtitles`. Display options stay local. With cloud saves, `saves/sync_controls` also keeps the default bindings and [profile bindings](local-players.md) in sync. Controller assignments stay on the device. Reserve the slots `purr_options` and `purr_controls` for these preferences.
