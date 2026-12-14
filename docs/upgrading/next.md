# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## Optional platform SDKs

Steam games now need a local [Steamworks SDK](../platforms/steam.md). Set its directory in Editor Settings and enable `platforms/steam` in each Steam export preset, including existing ones. The editor and templates no longer bundle Valve's runtime.

[Epic Online Services](../platforms/epic.md) adds Connect sign-in, lobby search, invitations and Godot multiplayer over EOS P2P. Supply the appropriate SDK and enable `platforms/epic_online_services` for each export that uses it.

Editor Settings shows the minimum and detected SDK versions. Newer packages are accepted. A preset with an enabled SDK now blocks export if the SDK is missing, too old or unavailable in the target templates. One folder can hold all three extracted EOS packages.

## Platform services

Games use GodotSteam, Game Center and Play Games directly. The self-hosted services and shared account, multiplayer, achievement, leaderboard, store, stats, feedback and live configuration APIs have been removed. Crash reports stay on the device. Apple and Android purchases use `AppStore` and `GooglePlayStore`.

[Saves](../api/saves.md) and [local profiles](../api/local-players.md) work without a sign-in call. Their new storage format includes profile names, progress and summaries. Existing development saves are incompatible.
