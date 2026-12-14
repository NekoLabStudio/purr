# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## Platform services

Games use GodotSteam, Game Center and Play Games directly. The self-hosted services and shared account, multiplayer, achievement, leaderboard, store, stats, feedback and live configuration APIs have been removed. Crash reports stay on the device. Apple and Android purchases use `AppStore` and `GooglePlayStore`.

[Saves](../api/saves.md) and [local profiles](../api/local-players.md) work without a sign-in call. Their new storage format includes profile names, progress and summaries. Existing development saves are incompatible.
