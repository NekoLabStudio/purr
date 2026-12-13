# Local players

`LocalPlayers.players` starts with the primary player. A guest can join for one session and share the primary player's world. To give a guest their own progress, remember them.

```gdscript
var guest = LocalPlayers.add_guest()
guest.remember("Ana")
guest.saves.save("character", {"level": 3})
InputBindings.set_player_profile(1, guest.profile_id)
```

Use the stable profile ID for controls. Renaming a player leaves the ID and saves intact. The input index is zero-based. Assign devices separately with [InputBindings](../modules/controls.md).

## Who's playing?

Wait for [the first sync](saves.md#the-first-load) before building the picker from `LocalPlayers.remembered`. Refresh it on `profiles_changed`. Call `LocalPlayers.add_guest(profile)` when someone chooses a profile, and `LocalPlayers.remove_guest(profile)` when they leave. A temporary guest has no saves of their own.

`profile.archive()` removes a profile from the picker and the current session. Its progress remains available. List `LocalPlayers.archived` to offer `profile.restore()`. Archiving, restoring and renaming sync through the primary player's cloud. If two devices change the same profile, use the names and archive states in `LocalPlayers.profile_conflict` to ask which to keep, then call `LocalPlayers.resolve_profile_conflict(profile_id, keep_local)`.

## Each player's menus

Give each player a `SubViewport` with `local_focus` enabled. Pass only their controller input to that viewport with `push_input()`. The project in `samples/split_focus` shows two menus side by side.
