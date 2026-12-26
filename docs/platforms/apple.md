# Apple platforms

## Getting started

Use a unique bundle identifier and choose a deployment target in the export preset. Configure only the services the game uses, register the matching App ID capabilities, then generate fresh profiles. Set the team for embedded exports. In App Store Connect configure the products, leaderboards, achievements and multiplayer groups used by the game. Use a development CloudKit container and sandbox purchases during testing. A signed build and a headless editor have different capabilities.

On macOS the engine targets 11 on Intel and 13 on Apple Silicon. The iOS and iPadOS templates target 15, and Apple TV targets 26. Check each class for later feature requirements. Test availability before presenting a button and handle the result of every request. Avoid treating a failed check as an empty account. See [Apple TV](apple-tv.md) for the storage and user model.

## Signing Xcode projects

For automatic signing on iOS, tvOS and visionOS, set **App Store Team ID** and leave the signing identities and provisioning profiles empty. Xcode uses **Apple Development** to sign the build, including Release. Choose distribution when exporting the archive.

For manual signing, set a profile UUID or specifier for the corresponding configuration. A Release profile defaults to **Apple Distribution**. An explicit identity takes precedence. Release builds read `GODOT_APPLE_PLATFORM_PROVISIONING_PROFILE_UUID_RELEASE` independently of the Debug override.

## Game Center

Enable Game Center in App Store Connect and in the export preset under Entitlements > Game Center (Codesign > Entitlements on macOS). Use the same bundle ID and a provisioning profile that includes the entitlement. Create an achievement and a leaderboard in App Store Connect. Replace the examples below with their identifiers.

```gdscript
func finish_level(score: int) -> void:
    var login: Dictionary = await GameCenter.authenticate()
    if not login.ok:
        push_warning(login.error)
        return
    var achievement: Dictionary = await GameCenter.report_achievement("first_steps")
    if not achievement.ok:
        push_warning(achievement.error)
    var result: Dictionary = await GameCenter.submit_score("high_scores", score)
    if not result.ok:
        push_warning(result.error)
```

Try `samples/game_center` in a signed build. If authentication fails, check the bundle ID, entitlement and account on the device. [GameCenter](../reference/GameCenter.md) also provides the system achievement and leaderboard screens.

For real-time matches, [connect a Game Center peer](game-center.md) and register the invitation handler before authenticating.

`GameCenter.load_friends()` lists the player's Game Center friends, once they agree to share them. Check the current permission with `await GameCenter.get_friends_authorization()` before offering a friends feature. Game Center exports include a default reason for asking. To explain how your game uses friends, set Application > Additional Plist Content.

```xml
<key>NSGKFriendListUsageDescription</key>
<string>Shows your Game Center friends in the game, so you can invite them.</string>
```

Connect `GameCenter.authentication_changed` before signing in. Clear your player-specific data when it fires. Use `get_game_player_id()` for game-scoped identity. Test `is_multiplayer_restricted()` and `is_personalized_communication_restricted()` before enabling those features. Keep identity and verification data out of logs.

Set `GameCenter.access_point_active` to show the native access point. Check the error returned by `show_dashboard()` and `show_player_profile(id)`. A friend's profile needs macOS 15, iOS or iPadOS 18, or tvOS 18. Use a friend from the latest successful friends request. Challenges and adding friends through the dashboard need macOS, iOS or iPadOS 26.

## Export capabilities and links

Leave unused entitlements disabled. On Mac, choose Codesign > Entitlements > Push Notifications to set the APNs environment. Embedded Apple presets already have Entitlements > Push Notifications. Enable Notifications separately for runtime registration and delivery.

Under Entitlements, App Groups takes registered identifiers. Associated Domains takes service and domain pairs such as `applinks:example.org`. Match both lists to your provisioning profile. If you supply a custom entitlements file or manual lists, include every selected value. Purr checks them and leaves them intact. Universal links also require a [website association file](https://developer.apple.com/documentation/xcode/supporting-universal-links-in-your-app).

[AppLinks](../reference/AppLinks.md) buffers incoming links. In `samples/app_links`, open the help screen by launching the Mac game with `--uri=examplegame://menu/help`. To test through the system, register the scheme in Application > Additional Plist Content and install a signed build.

```xml
<key>CFBundleURLTypes</key>
<array><dict><key>CFBundleURLSchemes</key>
<array><string>examplegame</string></array></dict></array>
```

Open a link with the game closed, then again while running. Check that the expected destination opens once per link. UIKit delivers scene URLs and web activities. The Mac delegate forwards URLs as arguments and may start another instance. Mac universal link activities use the application delegate when available. Validate untrusted URLs before routing. The queue is local to the running process and needs no network connection.

## iCloud saves

[Saves](../api/saves.md) uses CloudKit independently of Game Center. For a game on Mac, iPhone, iPad and Apple TV, use the same container for each app.

1. Create the container in Apple's developer portal, add it to each app and update the provisioning profiles.
2. Set `icloud/container` to its identifier, such as `iCloud.com.example.game`.
3. Export a signed build. Purr adds the CloudKit service and container entitlements when absent. Entitlements > Additional iCloud Containers can grant access to other registered containers. Saves uses only the primary one. If you supply your own lists, include CloudKit and every selected container. A mismatch stops export. See [ICloud](../reference/ICloud.md) for the XML.
4. Save a test slot in the development environment and verify that the container has a `PurrFile` record type with a `data` asset and a `metadata` string. Before shipping, [deploy the schema to production](https://developer.apple.com/documentation/cloudkit/deploying-an-icloud-container-s-schema). Development saves stay in development.
5. Verify a round trip using two signed builds in the same CloudKit environment. See the [Apple TV recovery checks](apple-tv.md#testing-recovery).

A Mac build distributed outside the App Store also needs `com.apple.developer.icloud-container-environment` set to `Production`. Test with a signed build. An unsigned editor run cannot access the game's container.

The first account check runs asynchronously. For direct file access use `await ICloud.refresh_account()`. Check `ICloud.get_account_status()` and allow a retry when the account is unavailable. A failed check does not establish that the player has no saves. Wait for `Saves.is_ready()` before offering an empty slot. Handle `LocalPlayers.player_changed` by reopening the appropriate cache. Signed-out saves remain separate.

Purr caches the zone change token together with the metadata for that account. Loss of this cache or token expiry triggers a full listing. Respect `retry_after` in native failures. Keep progress locally on network or quota errors and check [Apple TV storage limits](apple-tv.md) before relying on offline changes.

## In-app purchases

For local tests set Application > StoreKit Configuration to `res://Products.storekit` in the embedded export preset of `samples/app_store`. Purr copies the file beside the generated project and configures its launch scheme. Clear the option before sandbox tests. Test an interrupted purchase at each fulfilment step using the sample README.

Create non-consumables in App Store Connect. Use StoreKit 2 on iOS and iPadOS 15+, macOS 12+ and the supported Apple TV target. On Mac, Purr checks for an App Store receipt. An unsigned editor cannot buy products.

Connect `AppStore.entitlements_updated` and `AppStore.prices_updated` before `AppStore.load_products(["expansion"])`. These signals report independent results. Show the localised `get_product("expansion")` information when available. A missing price does not indicate loss of ownership.

```gdscript
func refresh_access() -> void:
    if not AppStore.are_entitlements_ready():
        return
    expansion_enabled = AppStore.owns("expansion")
```

Use `await AppStore.purchase("expansion")` and offer `await AppStore.restore()`. A pending purchase may complete later. Only grant access from verified current entitlements. Transaction history includes revoked purchases. Keep identifiers private. See [AppStore](../reference/AppStore.md) and `samples/app_store`.

Use sandbox accounts to test approval, cancellation, restore, a second device, offline relaunch, Family Sharing and revocation. Check that an unreachable catalogue does not delay a verified entitlement. Verify the [Xcode scheme setup](https://developer.apple.com/documentation/xcode/setting-up-storekit-testing-in-xcode).

## Consumables, passes and subscriptions

The shop sample includes an Xcode StoreKit configuration for all four product types. Connect `transaction_updated` before loading the catalogue. Send the verified purchase result and transaction updates through one delivery path. On launch check `get_unfinished_transactions()`. Never grant from a revoked or unverified transaction.

For consumables and non-renewing passes, record the transaction ID and grant together durably. Deduplicate replays before calling `finish_transaction()`. A pass also needs a game-defined expiry policy. A local-only ledger cannot prevent duplicate delivery across devices. On Apple TV protect grants against cache eviction before finishing. For purchases that require authoritative accounting, use a trusted service.

StoreKit manages non-consumables and auto-renewing subscriptions. Purr rechecks access when the app becomes active, when StoreKit reports a status change and around subscription expiry. A subscription can remain active during a billing grace period. Inspect `get_subscription_status()` for grace periods, billing retry and expiration. Check eligibility before presenting offers. Promotional signatures belong on a trusted signer. Refund and subscription management interfaces vary by OS. Follow the testing steps in `samples/app_store/README.md`.

## CloudKit records and sharing

Use [ICloud](../reference/ICloud.md) for application records. The `samples/cloudkit` project creates a private note and queries public notes. Define record types and indexes in the development container first. Check permissions with another account. Deploy schema and indexes to production only after testing with a signed build. Use these scopes deliberately.

| Database | Intended use | Constraints |
| --- | --- | --- |
| Private | Data belonging to the signed-in user | Counts towards their iCloud quota. Use custom zones for atomic batches. |
| Public | Shared data with explicit CloudKit roles | Readable by others subject to roles. No custom zones or multi-record atomicity. |
| Shared | Data another owner shares with the user | Access can change at any time. Use the supplied owner and zone. |

Keep returned revision handles for conditional updates. Re-fetch after relaunch, token invalidation or conflict. Inspect per-record errors even after submitting one batch. Save offline edits locally until confirmed and respect rate limits. Public fields are client-supplied. A claimed player ID is insufficient to prove ownership.

Enable `icloud/sharing` to accept invitations. Purr adds `CKSharingSupported` for the configured container. Use a dedicated custom zone. Never put private save files in a shared hierarchy. Connect the invitation signal before draining `take_share_invitations()`. Check `can_show_share()` before offering a native interface. Use the sharing scene with two test accounts and verify removal, read-only access, revocation and relaunch.

For incremental updates, apply the records and deletions from fetch_zone_changes() and save the returned token with the changes in one operation. If a token expires, rebuild that scope. Use fetch_database_changes() to discover changed or deleted zones. For delayed edits, queue_record_changes() saves an account-specific batch and send_pending_changes() retries the oldest batch. Queueing checks field names, parent references and values before writing. Lists must be nonempty and contain a single type. A corrupt later batch does not prevent an older valid batch from uploading. Inspect conflicts and partial successes before replay. TV storage can disappear, so explicitly opt into queue eviction only for recoverable data. Use parse_notification() on a remote payload to decide what to refresh.

## Turn-based games

[GameCenterTurnBasedMatch](../reference/GameCenterTurnBasedMatch.md) represents persistent GameKit matches. Connect the Game Center turn event signal before authentication and drain `take_turn_based_events()` at startup. Refresh from Game Center on resume even without an event.

Try `samples/turn_based` with two to four authenticated players. Use the same multiplayer compatibility group and enable Game Center in each build. The sample sends one byte per turn. Check the match's actual size limits before sending larger payloads. A write invalidates the snapshot. Reload by ID before the next move. Keep offline drafts locally and reconcile the current participant, outcomes and data before trying again. Test interrupted turns and expiry on separate devices.

## Notifications

Enable Application > Notifications for [Notifications](../reference/Notifications.md). Run `samples/notifications` on a signed device. Choose the reminder button to request permission. Check a foreground delivery, then repeat with the game in the background. Test cancellation and opening a notification after quitting. Use a badge on Apple TV. Check `supports_badge_updates()` for direct badge changes. Location triggers need a separate user grant on iPhone or iPad.

Select the APNs environment for remote updates and use a matching provisioning profile. Call `register_remote()` on launch and obtain the current device token through `take_events()`. Keep tokens private. CloudKit subscriptions and Game Center events use Apple's services. Sending your own pushes requires an APNs provider. For silent pushes on embedded platforms, enable Background Remote Notifications. A payload is queued in memory and acknowledged without waiting for game scripts. Delivery and background execution are discretionary. Reconcile the current data on resume even if the queue is empty.

## Sign in with Apple

Enable `apple/sign_in_enabled` and provision the Sign in with Apple capability. Use [AppleSignIn](../reference/AppleSignIn.md) separately from Game Center, iCloud and StoreKit. Request only necessary scopes. Store first-authorisation details securely and preserve them when absent on subsequent sign-ins. Support private relay email addresses.

The `samples/apple_sign_in` scene demonstrates native authorisation. For a trusted session, have your authentication service issue a challenge, validate the returned identity token and state and exchange the single-use authorisation code. Never package private signing credentials. Check revocation and retry temporary failures without deleting player data.

## Background work

Set unique reverse-domain task IDs in Application > Background Refresh Tasks and Background Processing Tasks on iPhone, iPad or Apple TV. Purr registers these at launch. Use [BackgroundTasks](../reference/BackgroundTasks.md) to request time. Check registration and submission separately. A grant may expire before the script runs. Save progress before suspension and reconcile on resume. The system sets the schedule. macOS uses the normal application lifecycle.

```gdscript
func _ready() -> void:
    BackgroundTasks.tasks_available.connect(handle_grants)
    handle_grants()
    if "org.example.refresh" in BackgroundTasks.get_registered():
        var result: Dictionary = await BackgroundTasks.schedule("org.example.refresh", 3600)
        if not result.ok:
            push_warning(result.error)

func handle_grants() -> void:
    for grant in BackgroundTasks.get_running():
        if grant.id == "org.example.refresh":
            var result := ConfigFile.new().load("user://preferences.cfg")
            BackgroundTasks.complete(grant.token, result == OK)
```

For asynchronous work, track each token once and cancel work on the expired signal. Test expiration and subsequent foreground recovery on a device. A silent push is a hint to check current state. Keep the authoritative data elsewhere.

For deferred HTTPS transfers use [BackgroundTransfers](../reference/BackgroundTransfers.md) and `samples/apple_transfers`. Enable outgoing network connections in a Mac sandbox. Check active tasks and receipts on launch and resume. Verify downloaded data, process each receipt once and then acknowledge it. Completion does not wake game scripts. Use idempotent upload endpoints and handle interrupted connections or missing TV receipts.

## Destinations, widgets and Live Activities

In an iPhone or iPad preset, add a registered App Group to Entitlements > App Groups and enter its identifier in Application > Widget Group. Register the extension bundle ID by appending `.widgets` to the game's bundle ID. Enable the group for both IDs. Export into a dedicated directory. Purr generates GameStatus.swift, GameWidgets.plist and GameWidgets.entitlements, adds an automatically signed extension target and embeds it in the game. Manual signing needs separate profiles for both targets. Desktop exports have no Xcode extension target. Apple TV has no corresponding home screen widget.

Start with `samples/widgets`. Replace the sample URLs with your associated domain. Publishing updates an atomic shared file, asks WidgetKit to reload and supplies destinations for Siri, Spotlight and Shortcuts. Data remains readable offline and may appear on a locked device. Publish only information the player expects to share. Clear it when the account changes. Treat incoming URLs as untrusted.

```gdscript
var error := GameWidgets.publish([{
    "title": "Expedition", "detail": "Ready to depart",
    "link": "https://example.org/expedition"
}])
if error != OK:
    push_warning(error_string(error))
```

Add a small, medium or large widget on iOS 15 or later. Check the last published card after closing the game. On iOS 16 or later run Read Game Status in Shortcuts without opening the game, then Continue Game and verify the destination in AppLinks. On iOS 17 or later publish two cards and use Next on the widget. The system controls refresh timing.

Check [GameWidgets](../reference/GameWidgets.md) before starting a Live Activity on iOS 16.2 or later. Test the Lock Screen and supported Dynamic Island presentations, update the progress, then end the activity. For remote updates enable APNs and request a token when starting. Check the latest push_token in get_activities() after launch and on resume. Forward changes privately to your provider. The content state contains detail and progress. See [ActivityKit push notifications](https://developer.apple.com/documentation/activitykit/starting-and-updating-live-activities-with-activitykit-push-notifications). The template does not start activities remotely.

For Handoff, list each reverse-domain type in Application > Handoff Types on both devices. Call `AppLinks.begin_handoff("org.example.level", "Expedition", url)` with a validated destination and call `AppLinks.end_handoff()` when leaving. Test with Handoff enabled on two devices using the same Apple Account. Read incoming links on launch and on links_available. For other shared files use AppLinks.get_group_directory() and handle missing groups and eviction.

## Nearby and shared games

Set `nearby/usage_description` to explain local discovery. Purr adds the Bonjour service `_purr-game._tcp` and enables inbound and outbound connections for Mac sandbox exports. Include that type in any custom Bonjour list. Use [Nearby](../reference/Nearby.md) with `samples/nearby` on a trusted network. Network.framework handles discovery and invitations. ENet carries gameplay. Admission tickets prevent accidental joins. The sample transport is unencrypted. Test denial, timeout, connection loss and host exit.

Enable `share_play/enabled` and the Group Activities capability for [SharePlay](../reference/SharePlay.md). Use macOS 12+, iOS or iPadOS 15+ or the TV template. Test `samples/share_play` in a FaceTime session. Check eligibility before activating, send a full snapshot to late participants and reconcile after disconnects. Session messages have no offline queue.

## System interfaces and credentials

Try `samples/apple_services`. [SystemDialogs](../reference/SystemDialogs.md) checks support before presenting sharing, file panels and settings. Mac sandbox file access requires Codesign > Entitlements > App Sandbox > Files User Selected set to Read-write for import and export. Handle cancellation and validate imported content. Apple TV lacks the mobile document picker and share sheet. Use DisplayServer for clipboard access where supported. AppStore.request_review() asks the system to present a review prompt. The system may suppress it.

Use [Keychain](../reference/Keychain.md) for small application credentials. Handle locked or missing items, clear credentials on sign-out and avoid logging them. Never store developer keys in an exported game. Check a signed test installation and verify separation between accounts and devices.

## Input, accessibility and diagnostics

Use Input and InputBindings for game controls and device motion. [GameController](../reference/GameController.md) adds Apple connection IDs, glyphs, remapping, optional controller sensors, lights and triggers. Match a controller by an explicit player action. SDL indices and Apple IDs are independent. Use [CoreHaptics](../reference/CoreHaptics.md) for supported hardware. Include `*.ahap` in non-resource filters for `samples/apple_input`. Test reconnects, remapping and interruptions with a real controller. Keep visual equivalents for every effect.

Run `samples/apple_system` with VoiceOver, Switch Control and keyboard or remote focus. Use [AccessibilityPreferences](../reference/AccessibilityPreferences.md) to adapt text size, motion, contrast, transparency and colour. Keep names, values, actions and focus order on Godot controls. On TV, announcements alone cannot replace the missing AccessKit control tree.

[DeviceStatus](../reference/DeviceStatus.md) reports thermal, power and battery information where supported. Capture debug signposts in Instruments with Points of Interest. Use public labels without personal data. Compare Godot's profiler, DisplayServer.screen_get_refresh_rate() and memory warning notifications before changing frame pacing. Debug intervals are disabled in release exports. These local features work offline without additional permissions.

For opt-in diagnostics connect DeviceStatus.report_received, check supports_reports() and call set_reports_enabled(true). On macOS 12+, iOS and iPadOS use the Xcode MetricKit simulation after subscribing. Apple TV does not support this API. Stop listening with set_reports_enabled(false). Treat crash information and device metrics as private. The game receives raw JSON locally. Apple controls [report delivery](https://developer.apple.com/documentation/metrickit).

## Health and location

Both services are disabled initially. Use `samples/apple_sensors` on a test device. Enable only the data types needed for the feature. Explain the purpose before requesting access and provide gameplay paths for declined or unavailable data. Keep sensitive information out of analytics, push payloads, widgets and shared records.

Set health and location options before exporting. On iOS and tvOS, disabled integrations retain their script bindings but omit the native permission handlers from the linked app. Re-export after changing these options. Use matching editor and template builds.

For iOS, set `application/liquid_glass_icon` to an Icon Composer .icon directory containing icon.json and its assets. Use Xcode 26 or later. Leave the field empty for PNG icons. On tvOS the default wide image preserves the project icon’s proportions by extending its edge pixels. Use dedicated layers for custom framing.

- On iPhone and iPad enable `health/enabled`, provide `health/read_description` and enable HealthKit for the signed app. Writing also requires `health/write_enabled` and `health/write_description`. [HealthKit](../reference/HealthKit.md) observes changes while running. An empty query cannot establish whether read access was granted.
- Set `location/enabled` and `location/usage_description` for [CoreLocation](../reference/CoreLocation.md). On iPhone and iPad background access requires `location/background_enabled`, `location/background_description` and an explicit request. Check reduced accuracy, revocation, sensor availability and timeouts. On TV use one-shot requests. Do not depend on events replaying before the manager is created.

Follow [HealthKit privacy requirements](https://developer.apple.com/documentation/healthkit/protecting-user-privacy) and [Core Location authorisation guidance](https://developer.apple.com/documentation/corelocation/requesting-authorization-to-use-location-services). Review the generated privacy manifest, capability list and App Store privacy disclosures for your use of data before distribution.

### Active view divisions

On iOS 27.1 and later, read the active divisions of the game view when the scene opens and again on changes. Keep interactive content clear of these regions. Recalculate after resizing even if the proportions stay the same. No special entitlement is required.

```gdscript
func _ready() -> void:
    DeviceStatus.view_divisions_changed.connect(update_layout)
    get_viewport().size_changed.connect(update_layout)
    update_layout()

func update_layout() -> void:
    var size := Vector2(DisplayServer.window_get_size())
    var to_canvas := get_viewport().get_screen_transform().affine_inverse()
    for division in DeviceStatus.get_view_divisions():
        var rect := to_canvas * Rect2(division.position * size, division.size * size)
        print(rect)
```

An empty array means the full view is available subject to normal safe areas. Avoid inferring posture from an empty array or from a window's aspect ratio.
