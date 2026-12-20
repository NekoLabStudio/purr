# Android

On Android, Purr signs players in with Google Play Games, can keep their saves in Play Games' saved games and sells through Google Play.

## Play Games

Play Games is off until the game sets `play_games/app_id` to its application ID: the number the Play Console shows under Play Games Services for the game. Then:

1. In the Play Console, set up Play Games Services for the game, with its credentials, and add achievements and leaderboards.
2. In the Android export preset, turn on Gradle Build > Use Gradle Build. Purr adds Play Games to the build: its plugin, Google's SDK and the application ID. Play Games isn't in exports without the Gradle build, and the export warns about it.

## Sign in and submit a score

Use the identifiers from the Play Console. Sign in silently at startup with `PlayGames.authenticate(false)`. If that fails, show a sign-in button. Call `PlayGames.authenticate()` from the button so Play Games can ask the player to sign in.

```gdscript
func finish_level(points: int) -> void:
    var login: Dictionary = await PlayGames.authenticate(false)
    if not login.ok:
        push_warning(login.error)
        return
    PlayGames.unlock_achievement("first_steps")
    PlayGames.increment_achievement("levels_completed", 1)
    PlayGames.submit_score("high_scores", points)


func show_scores() -> void:
    var result: Dictionary = await PlayGames.get_scores("high_scores")
    if result.ok:
        for entry in result.scores:
            print(entry.rank, " ", entry.name, " ", entry.score)
```

Use `increment_achievement()` only for incremental achievements. Play Games queues submissions, so a new score may take time to appear. Call [PlayGames.load_friends()](../reference/PlayGames.md#loadfriends) when the player opens the friends list. If they decline access, let them continue without sharing friends.

## Saved games

Turn on saved games in the Play Console and set `play_games/saved_games` in Project Settings. [Saves](../api/saves.md) tries silent authentication. Offer sign-in with `PlayGames.authenticate()` if the player needs to interact, then call `Saves.sync()`.

Purr compares the local save with the revision returned by Play Games. By default, if Play Games itself has multiple versions of a snapshot, the Android plugin asks it to select the most recently modified one. Only differences still visible to Purr can trigger [a save conflict](../api/saves.md#two-devices-two-saves).

## Check sign-in and recovery

With Play Games saves enabled, Purr switches the active profile and its preferences before `PlayGames.authentication_changed` or an awaiting sign-in caller runs. Stop the old game's autosave in `LocalPlayers.player_changed`, then wait for the new player's first restore. During a sign-in check, Purr holds scores, achievements and events for the previous player and submits them only if that player is confirmed.

If a sign-in check fails temporarily, the queued submissions stay in memory until the same player returns, the player signs out, a different player signs in or the game exits. Wait for authentication before submitting new progress.

Install a signed build on a test device. If sign-in fails, check the package name, signing certificate and tester account against the Play Console configuration.

If Play services become unavailable during play, only the current session retains the last authenticated player's cache. Local edits remain pending until the same player signs in again. A different player gets a separate cache. On a cold start, wait for sign-in and the first restore before offering a new game.

Save a slot, wait for `Saves.sync_finished` and check that `Saves.has_pending_uploads()` is false. On a second device, sign in with the same account and [wait for the first restore](../api/saves.md#the-first-load) before reading the slot. Try launching offline and retrying after reconnecting.

## Google Play Billing

Enable `google_play/billing` and Gradle Build > Use Gradle Build. Create one-time products in the Play Console. Connect [GooglePlayStore](../reference/GooglePlayStore.md)'s `changed` signal, then call `GooglePlayStore.load_products(["expansion"])`. Use `get_price()` to display the price and `owns()` to check access. Await `GooglePlayStore.purchase("expansion")` from the buy button. The plugin acknowledges purchases.

To test purchases, add a licence tester in the Play Console and install the game from a testing track.

## Choose what goes in an export

Install the matching Android templates and enable **Gradle Build > Use Gradle Build**. The SDK configuration in this tree targets API 36 with a minimum of 24. Each service can impose additional device, account or installation requirements. For a project created with older Purr templates, back up Android customisations and regenerate the Gradle build directory. Install all the new AARs with the templates. Adding only the old Play Games archive leaves Billing out.

| Project setting | What the export includes |
| --- | --- |
| `play_games/app_id` | Games v2 and the numeric app ID |
| `google_play/billing` | Billing and its permission |
| `google_play/assets` | Play Asset Delivery client |
| `google_play/updates`, `google_play/reviews` | Separate native update and review clients |
| `google_play/integrity`, `google_play/referrer` | Standard Integrity requests and Install Referrer |
| `google_play/pc_input` | Play Games on PC Input SDK |
| `android/device_info` | Device and display queries without a Google SDK. Also included with TV and distribution plugins |

On a direct APK or alternative-store preset, select **Google Play > Exclude** to omit the integrations even with a configured game ID. Keep essential assets in the base game for this preset. Use `PlayGames.is_available()` and `GooglePlayStore.is_available()` independently. The device bridge can be available without the Play Store. Await each operation and handle `unavailable`, cancellation and service-specific failures. Offer local play and retry on a later foreground event. An available client alone cannot establish that an account, product or feature is eligible.

Run `samples/android_tv` for focus, controller joins, local progress and a sign-in button. The optional actions in `play.gd` demonstrate the service calls. Replace example IDs and connect the actions to your own UI after enabling each service.

## Identity and game data

Register the package and certificate fingerprint for each test or release build in the Play Games configuration. Use the Play app signing certificate for builds distributed by Play. Authorise testers, publish the corresponding game definitions and check the linked OAuth client. See [platform authentication](https://developer.android.com/games/pgs/android/android-signin).

Listen for `PlayGames.authentication_changed` and refresh the profile and player-specific displays. After an initial authentication attempt the plugin checks again on resume. Results for another account can fail with `account_changed`. The ID belongs to the Play Games player. Authenticate the game's own account separately. For server access, set `play_games/server_client_id` to the public web client ID and send the one-time result of `request_server_auth_code()` directly to your server. For [Recall](https://developer.android.com/games/pgs/recall/recall-setup), send the session ID from `request_recall_access()` to a backend authorised to associate and retrieve tokens. Discard it on account change. Keep secrets, account records and tokens out of logs and exports.

Use [PlayGames](../reference/PlayGames.md) to load achievement descriptions, hidden state, steps and image URIs. Call `reveal_achievement()` when a hint becomes visible. Native image URIs can require Android content access. A submitted score may include a short non-sensitive tag. Fetch board IDs with `get_leaderboards()`, request daily, weekly or all-time rankings, and page the latest result with `get_next_scores(25)`. Stop on an empty page. Starting a new ranking request supersedes older ones. Use `get_player_score()` for the player's own rank. Keep friends optional and handle consent denial. Use `get_player()` and `show_player()` for profiles. Read `get_events()` before displaying event values and queue positive changes with `increment_event()`. Treat unavailable statistics as unknown.

### Saved game conflicts

The default preserves the existing most-recent policy. For [native snapshot conflicts](https://developer.android.com/games/pgs/android/saved-games), select Manual in `play_games/conflict_policy`. Connect `PlayGames.snapshot_conflict` before the first sync. Display the name, modification times and summaries from first and second, ask which to retain, then await `resolve_snapshot(conflict.conflict_id, use_second)`. A later conflict can replace the pending one. Retry sync after resolution. Keep local edits until sync succeeds. Continue to handle the separate `Saves.conflict` for diverging Purr revisions. Other SDK policies select longest play time, highest progress or last known good.

If Play Games is checking the player's identity, `resolve_snapshot()` waits for the result. A temporary sign-in failure or a `busy` reply leaves the conflict open. Retry after confirming the same player and conflict ID. Discard the choice if the player changes.

For direct snapshots, call `get_save_limits()` before writing. The encoded slot name must fit 100 characters. Supply optional `played_ms`, `progress` and `cover_png` metadata. Use an image within the reported byte limit and four megapixels. Use `show_saved_games()` for the picker. Reload the selected file before editing and reserve Purr's own slots for Saves.

## Purchases and subscriptions

If you replace the catalogue during a purchase, Purr applies the last requested catalogue after purchase callbacks return. Read `get_transactions()` before awaiting other work. Keep any unfulfilled products in the catalogue so you can recover their tokens and finish delivery.

The original `load_products()` flow is for durable one-time items. For a mixed catalogue, connect `changed` first, then call `GooglePlayStore.load_catalogue(["expansion"], ["coins"], ["pass"], true)`. Each ID belongs to exactly one category. The final flag delegates acknowledgement to your server. With false the client attempts acknowledgement of completed durable purchases and subscriptions. Consumption acknowledges consumables. Check the [Billing integration guide](https://developer.android.com/google/play/billing/integrate) and [verification guidance](https://developer.android.com/google/play/billing/security).

- Wait for `are_entitlements_ready()` before interpreting a negative ownership result. A failed refresh can retain the last good in-process snapshot. Sign-out, refunds and subscription changes require authoritative reconciliation. Call `restore()` to refresh. There is no durable entitlement cache across process death.
- Wait for `get_product_details(id)` to return `available = true` before displaying offers. An empty dictionary means no current details. An unavailable product includes the SDK’s per-product `status_code`. One-time offers can include tags, full price in micros, start and end times, quantity limits, rental periods or pre-order dates. Fields ending in `_ms` use Unix milliseconds. Instalment plans report `payments` and `renewal_payments`. Each subscription offer has a base plan, token and ordered pricing phases. Show the currency, billing period, cycles and recurrence, including free or introductory periods and the subsequent price. Refresh before retrying an expired offer.
- Pass the selected token to `purchase_offer()`. For a replacement, supply the old purchase token and the supported replacement mode. Use the [item-level replacement modes](https://developer.android.com/google/play/billing/subscriptions) from the pinned SDK. Modes 1 through 6 mean time proration, prorated charge, no proration, full charge, deferred replacement and keep existing respectively. Include both products in the catalogue. Only single-product replacements are supported. Pass an opaque account identifier or an empty string. Transactions report `account_id` when Play returns it. Confirm the account with the backend before fulfilling a restored order. Use `manage_subscription()` for the native management link.
- Reconcile `get_transactions()` after every change, on startup and after interruptions. Never grant a pending or suspended purchase. Validate the package, token, product, quantity, state and account with the Google Play Developer API on your backend. Persist an idempotent grant keyed by the verified purchase token before consuming or acknowledging it. Retry failed fulfilment without duplicating grants. Never award currency solely because a callback returned success.
- Configure real-time developer notifications on the backend and re-query the Developer API after notifications. Reconcile renewals, expiry, grace periods, cancellation, voids and refunds even if the client never reopens. Keep service account credentials on the backend. Test delayed approval, denial, repeated callbacks, process death and restore with licence testers.

## Asset packs

Build a separate PCK for each pack, keeping shared dependencies in the base project. Exclude the source PCKs and any duplicated content from the base export. Enable `google_play/assets`, select AAB and add entries to **Google Play > Asset Packs** using `name:delivery:res://path.pck`. Examples are `intro:install-time:res://packs/intro.pck`, `music:fast-follow:res://packs/music.pck` and `levels:on-demand:res://packs/levels.pck`. Use unique lowercase names starting with a letter, up to 50 letters, digits and underscores. The exporter stages the PCK under its pack name. Check the compressed bundle against current Play Console limits.

Use [GooglePlay](../reference/GooglePlay.md) and the [delivery state definitions](https://developer.android.com/guide/playcore/asset-delivery/integrate-java). Observe `pack_changed` before requesting a pack. Status 4 means completed. Check the error code on failure and free storage before retrying a space error. Use `confirm_download()` when Play requires consent. Cancel downloads with `cancel_pack()`. For extracted packs mount the current path with `ProjectSettings.load_resource_pack()` before using `ResourceLoader.load_threaded_request()`. See `download()` and `pack_changed()` in the sample. Never persist an absolute path across updates. For install-time content, use the reported `file` and byte `offset` to mount the PCK inside its split APK. Verify mounting on a Play installation before relying on it. Remove unused downloaded packs only after releasing resources.

For [texture compression targeting](https://developer.android.com/guide/playcore/asset-delivery/texture-compression), keep a fallback such as `levels.pck` and place any of `levels.astc.pck`, `levels.etc2.pck` and `levels.s3tc.pck` beside it. Supply the same resource paths in each pack with textures prepared for that format. Purr detects these siblings during export and configures the splits. It does not transcode textures. Exclude all source packs from the base export. Play delivers one variant at `textures/levels.pck`. Without variants the original path `levels.pck` stays unchanged.

With [bundletool](https://developer.android.com/tools/bundletool) on the path, run `python3 modules/play_games/tests/bundle_size.py game.aab --max-bytes 100000000` from the engine repository. Replace the example budget with your own limit. The script validates the bundle, generates temporary APKs with local debug signing when available and checks the largest estimated compressed install. Use `--modules base,levels` to measure a specific combination. Check Play Console separately before release.

To try the sample, run \`purr --headless --path samples/android_tv -s build_pack.gd\`. Enable asset delivery, add \`levels:on-demand:res://levels.pck\`, exclude \`*.pck\` from the base game, then export a bundle for a test track. Select **Download bonus level**. A successful mount loads a Label scene on a background thread. The headless suite tests the same mount using a locally generated pack.

## Distribution services

- For [updates](https://developer.android.com/guide/playcore/in-app-updates/kotlin-java), check availability, priority and days of staleness on resume. Restart a developer-triggered immediate flow with `start_update(true)`. For flexible updates call `start_update(false)`, observe `update_changed`, and offer `complete_update()` after download. Save before restarting. Test from an older version installed by the same Play account.
- Request a [review](https://developer.android.com/guide/playcore/in-app-review) at a natural break. Completion gives no rating or guarantee that a prompt appeared. Avoid gating rewards on a review. Do not rely on mobile update or review UI being available on TV.
- For [standard Integrity](https://developer.android.com/google/play/integrity/standard), link a Cloud project, await `prepare_integrity(project_number)` and then `request_integrity_token(request_hash)` for a specific action. The trusted server must decode the token, match the request, package and freshness, prevent replay and evaluate the verdict. Use `show_integrity_dialog()` for an applicable server-directed remediation, then prepare and request again. Handle transient failures with bounded backoff. Do not include raw personal data in the hash field.
- Use `get_install_referrer()` only when attribution is needed and permitted. Process [installation metadata](https://developer.android.com/google/play/installreferrer/library) once per installation and minimise retention. Treat the referrer as untrusted data.

## TV, Google TV and Play Games on PC

For [TV](https://developer.android.com/training/tv/start/start), enable **Package > Show In Android TV** in a Gradle export. Set a landscape orientation, application icon and a 320 by 180 PNG under **TV Banner**. Turn on **TV Only** to require Leanback. Select TV Resolution to request 720p, 1080p or 4K at the highest advertised matching refresh rate. The default leaves the mode to the system. TV Low Latency requests minimal post-processing on supported Android 11 or newer TVs. These are preferences and the system may decline them. Request a gamepad only if the game is unplayable with a remote. Check all other declared hardware requirements in the merged manifest. Use `GooglePlay.get_device_info()` for UI mode, display modes, HDR, font scale, memory, touch, input and Store hints. A D-pad hint cannot reliably identify every remote.

Use Control focus and input actions. The D-pad centre maps to Enter. Restore focus when closing the keyboard or native UI. Save on pause, let the system handle Home and make Back dismiss the focused editor first. The sample reserves disconnected guests until a player presses Start to reclaim the oldest open seat. For named accounts ask the player to select a profile before rejoining. Use InputBindings for gameplay profiles, prompts and dead zones. Test remote-only navigation, controller removal, large text, contrast, TalkBack, audio interruptions, sleep and safe margins before publishing.

For [Play Games on PC](https://developer.android.com/games/playgames/pc-compatibility), include x86_64, enable resizing, avoid requiring touch and test pointer capture and keyboard focus across window changes. Enable `google_play/pc_input` to register [Input SDK controls](https://developer.android.com/games/playgames/input-sdk-start). See `publish_controls()` in the sample. Use stable numeric IDs and Android key codes. Republish when the context or binding changes. Listen for `GooglePlay.input_map_changed` and update prompts by action ID. Keep the engine input map authoritative so the platform can translate the remapped controls once. Review the SDK data collection requirements before opting in.
