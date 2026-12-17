# Local players

The primary player is always first in `LocalPlayers.players`. A temporary guest can share that player's world for one session. Remember a guest to give them their own progress, name and controls.

Wait for [the first restore](saves.md#the-first-load) before offering to create a profile. For example, when a second player joins:

```gdscript
var guest = LocalPlayers.add_guest()
guest.remember("Ana")
if guest.saves != null:
    guest.saves.save("character", {"level": 3})
    InputBindings.set_player_profile(1, guest.profile_id)
```

Use the stable profile ID for controls. Renaming a player leaves the ID and saves intact. The input index is zero-based. Assign devices separately with [InputBindings](../modules/controls.md).

## Who's playing?

Build the picker from `LocalPlayers.remembered`. Refresh it on `profiles_changed`. Call `LocalPlayers.add_guest(profile)` when someone chooses a profile, and `LocalPlayers.remove_guest(profile)` when they leave. A temporary guest has no saves of their own.

When `LocalPlayers.player_changed` fires, close the picker and discard the old profile references. After the new account's first restore, rebuild the picker.

## Archive and restore profiles

`profile.archive()` removes a profile from the picker and the current session. Its progress remains available. List `LocalPlayers.archived` to offer `profile.restore()`. Archiving, restoring and renaming sync through the primary player's cloud. If two devices change the same profile, use the names and archive states in `LocalPlayers.profile_conflict` to ask which to keep, then call `LocalPlayers.resolve_profile_conflict(profile_id, keep_local)`.

## Each player's menus

Give each player a `SubViewport` with `local_focus` enabled. Pass only their controller input to that viewport with `push_input()`. The project in `samples/split_focus` shows two menus side by side.
