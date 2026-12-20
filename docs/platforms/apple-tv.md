# Apple TV

To export a game for Apple TV, install Purr's export templates and add a tvOS preset. Export the Xcode project, then archive and upload it from Xcode. Before shipping, [test recovery](#testing-recovery) with an empty cache.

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

New tvOS presets enable per-user storage by default, even without iCloud. Under **Entitlements > User Management**, keep `runs-as-current-user-with-user-independent-keychain`. Despite the name, [tvOS separates app data and preferences for each Apple TV user](https://developer.apple.com/documentation/tvservices/mapping-apple-tv-users-to-app-profiles). Shared Keychain items require a separate opt-in. An empty User Management setting disables this separation.

Each Apple TV user can have several remembered guests. Those profiles and their saves belong to that user's storage. CloudKit syncs the private database of the signed-in iCloud account. Two devices using the same iCloud account can therefore see the same cloud saves. Check the active player's data on every launch. When `LocalPlayers.player_changed` fires, close the previous player's menus and reload the current player's data.

## Testing recovery

Use a test account, a signed Apple TV build and a second device sharing the same iCloud container and environment.

1. Save a game on Apple TV. Remember a guest, save their progress and change a binding. Wait for a successful `Saves.sync_finished` with no pending uploads. Check the second device can load both saves and the binding.
2. Start with an empty cache on Apple TV, for example by reinstalling the test build. Launch offline. Check the game offers a retry while `Saves.is_ready()` is false. Reconnect and verify the profile picker, progress and binding recover without creating a new guest.
3. Switch to another Apple TV user with a different iCloud account. Check the first user's saves and profiles disappear. Switch back and verify they return.
4. Edit the same slot on both devices while offline. Reconnect one device and let it finish syncing before reconnecting the other. Resolve the conflict on the second device, then check both devices load the chosen copy.
