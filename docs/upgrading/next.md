# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

- `lobbies/backend` in Project Settings (`automatic`, `online` or `platform`): set to `platform` to keep lobbies on Steam or Game Center while still using the online services for accounts, crash reports and the rest. In `online/`, a game can also set `lobbies: false` in `GAMES` to refuse crossplay lobbies and matchmaking on the server.
- Steam lobbies now turn on `server_relay` on `SteamMultiplayerPeer`, so 3+ player peer-to-peer RPCs relay through the host out of the box.
- `Account.sign_in()` skips calling `/auth/steam` on Valve's Spacewar test app (480) and skips Game Center on macOS builds without the Game Center entitlement (`GameCenter.is_available()`).
