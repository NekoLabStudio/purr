# Saves

A save slot holds one player's progress. Each write replaces the local copy immediately. With cloud storage, wait for the first restore before deciding whether to create a new save.

```gdscript
func save_journey(position: Vector3, chapter: int) -> bool:
    return Saves.save("journey", {"position": position}, {"chapter": chapter})
```

A return value of `true` means the local write succeeded. The summary travels with the save. Use 1 to 64 lowercase letters, digits, hyphens or underscores for the slot name. Use values Godot can serialise without objects.

Read a slot with `Saves.load("journey")`. An absent slot loads as `null`. Use `Saves.has("journey")` to distinguish it from a stored `null`.

## Where saves go

In Project Settings, `saves/backend` defaults to `automatic`. An initialised [Steam](../platforms/steam.md) client takes priority, followed by a configured [iCloud](../platforms/apple.md#icloud-saves) container or [Play Games](../platforms/android.md#saved-games) saved games. Otherwise the game uses local storage. Choose `steam`, `icloud`, `play_games` or `local` to restrict the choice. Choose [PlayFab](../platforms/playfab.md#cloud-saves) explicitly with `playfab` and sign in before saving. Changing backend or account selects a separate cache.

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

Restoring the new player's settings can emit option, binding and profile signals before `player_changed`. During that switch, save and removal calls return `false`. Discard any autosave from the previous session. Resume autosaving with the new player's progress after the first restore.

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

## Deletion and recovery

Use `Saves.remove("campaign")` to remove an existing slot. A deletion retains a small revision record, so a second device can distinguish it from an unavailable file. The slot disappears from get_slots() and has() immediately. A simultaneous edit causes a conflict. The deleted side has `purr_deleted` in its summary. Reserve that field for Purr. Update every build that shares these saves before enabling deletion. Older versions can display an empty slot for the deletion record.

Inspect `Saves.get_slot_info("campaign")` for the revision, pending changes, conflict, deletion and corruption flags. A damaged record blocks a normal write. During recovery Purr preserves the damaged disk file beside the original with a .corrupt suffix before replacing it with a validated cloud copy. Local-only damage and an unsuccessful backup require explicit recovery. Never rely on Apple TV keeping a backup.

Use `Saves.get_sync_status()` for readiness, errors, conflict count, available local bytes and retry delay. iCloud retries transient failures on later sync passes with increasing delays, respecting longer server delays. A quota failure needs free space in the player's iCloud account. Disk space does not measure the iCloud quota or the TV preferences budget.

Try `samples/cloud_saves` locally, then sign two exports with the same iCloud container. Advance once and wait for upload. Disconnect each device, advance to different levels, reconnect and compare the two summaries. Try both resolutions and an account change. The sample allows cached offline play and waits for restore when there is no cache.

### Moving a device save to a cloud backend

Use `Saves.read_device_slot("campaign")` to inspect a primary slot left by the local backend. Pass `true` as the second argument for the configured iCloud container's signed-out cache. This reads the platform store, including tvOS preferences, without changing players or contacting the service. No signed-in account can be selected by this method. Check `ok`, `found` and `deleted` before decoding `data`. Preserve unsupported data.

Wait for the first restore before writing a cloud campaign. Confirm ownership of unbound data, compare revisions and recheck the player before saving. Keep the original until recovery is verified.

Use the current primary player's `PlayerSaves.get_device_import(id, source)` after restore. Give related saves a stable ID and each source its own key. After verifying ownership call `record_device_import(id, source, "", true)` before copying. After the destination save succeeds, record the source revision with the same call. A crash between these writes leaves a retryable claim. Compare the destination again on retry. To skip a revision for this account only, pass its revision with `false`. Stale players cannot write receipts. Device receipts can be evicted and do not replace game-specific conflict checks.
