# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## What's new

- Rebuild Apple templates alongside the editor. iOS and tvOS exports now link native location and health handlers only when enabled. iOS accepts Icon Composer packages and tvOS preserves proportions when fitting square icons.

- [PlayFab](../platforms/playfab.md) adds sign-in, linked accounts, remote configuration, statistics, leaderboards, friends, inventory, CloudScript, telemetry, lobbies, matchmaking and server requests. Select `playfab` explicitly for small cloud saves. The Windows x86_64 editor and templates include Purr’s Party adapter. To use networking and chat, supply Microsoft’s `PartyWin.dll` and enable `platforms/playfab_party`.

- Re-export games with the updated editor if Steamworks or Epic Online Services libraries were missing. The editor now packages the selected desktop libraries and embeds Epic's iOS framework. For EOS on Android, install the updated Android templates and regenerate the Gradle project after backing up customisations. Set `epic_online_services/client_id` for the login URL scheme.
- [Android exports](../platforms/android.md) now select Play Games, Billing and Google Play distribution services independently. Reinstall the matching Android templates and regenerate custom Gradle projects after backing up local changes. The editor rejects missing plugins and Billing archives that predate catalogue-scoped ownership updates. Use Google Play > Exclude for alternative stores. Asset pack exports recognise neighbouring `.astc.pck`, `.etc2.pck` and `.s3tc.pck` files as texture variants. Move unrelated files with these suffixes or rename them.
- During a temporary Play services outage, Saves keeps the current player's cache for the rest of the session and queues edits for that account.
- Save and removal calls made by preference or profile callbacks during an account switch return `false` until `LocalPlayers.player_changed` fires. Play Games switches profiles before sign-in completes.
- Play Games keeps progress queued during reauthentication in memory across temporary failures and submits it only for the original player. Snapshot choices wait for the identity check. Google Play Billing defers catalogue changes until purchase callbacks return.
- PlayGames adds authentication changes, player profiles, events, statistics, Recall, configurable snapshot conflicts and leaderboard time spans. GooglePlayStore adds consumables, subscriptions, offer details and explicit entitlement readiness. The new GooglePlay singleton handles distribution services and Android device information.

- [Apple exports](../platforms/apple.md) now support additional iCloud containers, App Groups and Associated Domains, plus Game Center and push entitlements on Mac. Export rejects mismatched CloudKit lists. Game Center exports supply the friend permission reason unless you provide one. AppLinks queues incoming URLs.
- GameCenter now tracks player changes, checks multiplayer restrictions and exposes friends authorisation, filtered friends, the access point, dashboard and player profiles.
- CloudKit account discovery is asynchronous. Await ICloud.refresh_account() for direct file access and check Saves.is_ready() before offering a new slot. File listings now reuse cached change tokens. Use the GameCenter and ICloud singletons directly instead of constructing instances.
- AppStore reports entitlement readiness separately from catalogue loading. Its changed signal may fire twice during loading. Check are_entitlements_ready() before interpreting a missing purchase. Product details, current ownership and transaction history are available for non-consumables.
- Call `close()` before reusing a GameCenterMultiplayerPeer for a different match. An overlapping search returns `ERR_BUSY` and a new match request on an active peer returns `ERR_ALREADY_IN_USE`. You can still invite players to the current match.
- Wait for the Game Center invite screen to close before sending another invitation. Cancelling an invitation leaves the current match connected. Rejoining players start with fresh packet queues and sequence numbers. Disconnect signals retain the departing peer's original ID if a handler changes hosts or closes the match.
- GameCenter now supports persistent turn-based matches, invitations, exchanges and buffered turn events. Try the two-to-four-player sample in `samples/turn_based`.
- ICloud provides native records, queries, subscriptions and sharing alongside file saves. Enable `icloud/sharing` for sharing invitations.
- AppStore supports consumables and subscriptions. Record consumable and non-renewing grants durably before finishing their transactions.
- Apple exports support opt-in notifications and Sign in with Apple. Embedded exports now omit the tvOS user-management entitlement on other targets.
- Apple exports add optional nearby networking, SharePlay, Handoff, background tasks and StoreKit test configurations. iPhone and iPad exports can generate a widget extension with Shortcuts and Live Activities. See [Apple setup](../platforms/apple.md) for the additional bundle ID and signing requirements.
- New native APIs cover system dialogs, Keychain, controller features, Core Haptics, accessibility preferences and device status. HealthKit and Core Location require explicit project settings and usage descriptions.
- [Saves](../api/saves.md) now reports sync and slot state and propagates deletions. Reserve the summary key `purr_deleted`. Update all devices sharing the same saves before using remove().
