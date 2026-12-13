# Apple TV

Purr exports to tvOS. Godot doesn't yet; Purr carries the work in progress on adding it (Godot's [pull request 118332](https://github.com/godotengine/godot/pull/118332)) as patches, with a few additions of its own.

Install Purr's export templates, add a tvOS export preset and export an Xcode project. Archive and upload it from Xcode as with any Apple TV app.

## Input

The Siri Remote arrives as keys and a joypad, so Godot's default UI navigation works with it:

- The clickpad's edges (or D-pad) are the arrow keys, and its click is Enter.
- Play/Pause is the media play key (`KEY_MEDIAPLAY`).
- Where a finger rests on the touch surface is a joypad's left stick, on device -3, which actions bound to all devices hear.
- Menu goes back. By default it returns to the Home screen. With `get_tree().quit_on_go_back` off, the game gets `NOTIFICATION_WM_GO_BACK_REQUEST` and `KEY_MENU` instead, and decides what back means.

Game controllers work as on other platforms.

## Text input

Editing a `LineEdit` brings up the system keyboard. The `LineEdit`'s maximum length applies, and dismissing the keyboard with Menu stops editing.

## Saves

On Apple TV, `user://` points to Caches. The system can clear it between launches. Set up [iCloud](apple.md#icloud-saves) and wait for [Saves](../api/saves.md) to finish restoring the active user's data before offering a new game or showing the profile picker. A failed sync can mean the account is unavailable even when that account has progress.

Purr keeps a copy of small pending changes in preferences while waiting for iCloud. Purr limits the combined preferences, including pending saves and other settings, to 400 KiB when adding saves. Larger changes are vulnerable to eviction until uploaded. With local storage alone, writes beyond the preferences budget fail. The export warns when iCloud is missing.

Keep per-user data enabled under Entitlements > User Management. Profiles belong to the active user's cloud. When `LocalPlayers.player_changed` fires, close the previous player's menus and reload the current player's data.

## Testing recovery

Use a test account, a signed Apple TV build and a second device sharing the same iCloud container and environment.

1. Save a game on Apple TV. Remember a guest, save their progress and change a binding. Wait for a successful `Saves.sync_finished` with no pending uploads. Check the second device can load both saves and the binding.
2. Start with an empty cache on Apple TV, for example by reinstalling the test build. Launch offline. Check the game offers a retry while `Saves.is_ready()` is false. Reconnect and verify the profile picker, progress and binding recover without creating a new guest.
3. Switch to another Apple TV user with a different iCloud account. Check the first user's saves and profiles disappear. Switch back and verify they return.
4. Edit the same slot on both devices while offline. Reconnect one device and let it finish syncing before reconnecting the other. Resolve the conflict on the second device, then check both devices load the chosen copy.
