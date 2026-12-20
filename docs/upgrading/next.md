# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## Changes to check

- Existing development saves are incompatible with the new format for progress, summaries and local profiles. Start with fresh test data. [Saves](../api/saves.md) and [local profiles](../api/local-players.md) work without a sign-in call.
- The self-hosted services and the shared account, multiplayer, achievement, leaderboard, store, stats, feedback and live configuration APIs have been removed. Use GodotSteam, Game Center or Play Games directly. Use `AppStore` and `GooglePlayStore` for purchases. Crash reports stay on the device.
- Steam games need a local [Steamworks SDK](../platforms/steam.md). Set its directory in Editor Settings and enable `platforms/steam` in each Steam export preset, including existing ones. The editor and templates no longer bundle Valve's runtime.

## What's new

[Epic Online Services](../platforms/epic.md) adds Connect sign-in, lobby search, invitations and Godot multiplayer over EOS P2P. Supply the appropriate SDK and enable `platforms/epic_online_services` for each export that uses it.

Editor Settings shows the minimum and detected SDK versions. Newer packages are accepted. A preset with an enabled SDK now blocks export if the SDK is missing, too old or unavailable in the target templates. One folder can hold all three extracted EOS packages.

## Fixed

- If a force or rev light write fails, Purr now immediately tries to stop the effects and releases the wheel. A failed write no longer counts as a successful change.
- On macOS, Purr now switches the Thrustmaster TS-PC Racer into standard mode at startup. It recognises the captured T300 Ferrari 488 GT3 configuration for advanced mode and uses the base's rotation range when a T300 or TS-PC reports the shared advanced mode USB ID.
- On macOS, Purr sends the extra setup reports for the Thrustmaster TX, TS-XW, TS-PC and T248 before opening force feedback. It retries USB startup while looking for a wheel if the interface was initially busy.
- On macOS, Purr now looks for the Thrustmaster TX, TMX and TS-XW over USB before they appear as HID wheels. It tracks each wheel by USB port during startup and recognises the T300 base with the F1 rim and other attachments.
- The Logitech G920 and G923 for Xbox now use the correct USB write for their interrupt endpoint. Purr also checks which interface can take a wheel's force reports and reads steering from a separate joystick interface on Logitech wheels that use one.
- The Logitech G PRO and RS50 now use the joystick's steering report ID and axis layout for damping and friction, so other reports cannot be mistaken for steering movement.
- On macOS, unplugging an idle wheel now ends its force feedback session even when the force hasn't changed. A wheel still starting up no longer hides another wheel that's ready to use.
