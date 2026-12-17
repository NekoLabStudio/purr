# Apple platforms

## Game Center

Enable Game Center in App Store Connect and under Entitlements > Game Center in the export preset. Use the same bundle ID and a provisioning profile that includes the entitlement. Create an achievement and a leaderboard in App Store Connect. Replace the examples below with their identifiers.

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

`GameCenter.load_friends()` lists the player's Game Center friends, once they agree to share them. Game Center asks with a reason the game gives: Purr's iOS, Apple TV and visionOS exports add one ("Shows your Game Center friends in the game, so you can invite them."). On macOS, a game that lists friends adds it to the export preset's Application > Additional Plist Content:

```xml
<key>NSGKFriendListUsageDescription</key>
<string>Shows your Game Center friends in the game, so you can invite them.</string>
```

## iCloud saves

[Saves](../api/saves.md) uses CloudKit independently of Game Center. For a game on Mac, iPhone, iPad and Apple TV, use the same container for each app.

1. Create the container in Apple's developer portal, add it to each app and update the provisioning profiles.
2. Set `icloud/container` to its identifier, such as `iCloud.com.example.game`.
3. Export a signed build. Purr adds the CloudKit service and container entitlements when absent. If you supply your own lists, include CloudKit and the game's container. See [ICloud](../reference/ICloud.md) for the XML.
4. Save a test slot in the development environment and verify that the container has a `PurrFile` record type with a `data` asset and a `metadata` string. Before shipping, [deploy the schema to production](https://developer.apple.com/documentation/cloudkit/deploying-an-icloud-container-s-schema). Development saves stay in development.
5. Verify a round trip using two signed builds in the same CloudKit environment. See the [Apple TV recovery checks](apple-tv.md#testing-recovery).

A Mac build distributed outside the App Store also needs `com.apple.developer.icloud-container-environment` set to `Production`. Test with a signed build. An unsigned editor run cannot access the game's container.

## In-app purchases

Create non-consumables in App Store Connect. Enable In-App Purchase on iOS and Apple TV. Connect [AppStore](../reference/AppStore.md)'s `changed` signal before calling `AppStore.load_products(["expansion"])`. Show `AppStore.get_price("expansion")` and unlock content when `AppStore.owns("expansion")` is true. Await `AppStore.purchase("expansion")` from the buy button and `AppStore.restore()` from Restore Purchases.
