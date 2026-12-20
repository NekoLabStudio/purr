# App Store purchases

Run with an unsigned macOS editor to see the unavailable state. For automated checks use `purr --headless --path samples/app_store -s test.gd` from the repository root.

For sandbox testing on iOS or iPadOS 15+, tvOS 26+ or macOS 12+ (13+ on Apple Silicon), use a signed build with In-App Purchase enabled, the sandbox app’s bundle identifier and a configured non-consumable. Replace product_id in main.gd. The Mac build must have an App Store receipt. Only use test products and accounts.

Verify that ownership appears independently of prices. Buy, restart offline, reconnect, then restore on a second device. A missing price should prevent buying without hiding verified ownership. Request a sandbox refund and check that the unlock disappears after StoreKit delivers the revocation. Test cancellation and Ask to Buy without granting access before approval.

The sample keeps no purchase history or account identifiers on disk. Never use the absence of a price or a failed ownership check to erase player data.

## Local StoreKit tests

In the embedded export preset select Products.storekit under Application > StoreKit Configuration. Export and check the Run scheme in Xcode. Purr places the test file beside the project and keeps it outside the app target. Disable this option for sandbox testing. On macOS the receipt guard may prevent local testing in unsigned builds.

Use the default unlock, then change the main node's product_id to monthly. Use Xcode's transaction manager to renew, interrupt billing, enter a grace period and expire the subscription. Refresh and check the status after each change. For family purchases enable Family Sharing on the product in the test configuration. For promotional offers request a compact JWS from a trusted offer-signing service. Never store signing keys in the game. Apple decides eligibility.

## Delivering consumables and passes

The catalogue includes coins and pass for transaction tests. The example shop deliberately only sells products whose ownership StoreKit can restore automatically. A real game must supply durable delivery for the other two types.

1. Connect transaction_updated before load_products. Handle purchase results and listener updates through the same delivery path. At launch also inspect get_unfinished_transactions. Never grant unverified or revoked entries.
2. Save the grant and transaction_id together in one durable operation. A repeat delivery with that ID should find the recorded grant. For a non-renewing pass calculate expiry from purchased_at using the game's terms. The owns method excludes both types.
3. Await finish_transaction only once the grant is durable. If interrupted, recover unfinished transactions on relaunch and retry completion without granting again. Test by terminating before saving, after saving and after finishing.
4. On Apple TV a local cache can be evicted. Ensure durable storage beyond that cache before acknowledging a purchase. A client-only ledger cannot guarantee exactly-once cross-device delivery for a valuable virtual currency. Consider a trusted service for that use case.

## Review requests

In a signed development build, call `await AppStore.request_review()` after a natural break in gameplay. A successful result indicates that the request reached StoreKit. Apple controls whether a prompt appears and does not report the response. tvOS returns `unsupported`. No additional entitlement is required. The unsigned editor test verifies the unavailable case without prompting.

## Automated checks

Run `modules/app_store/tests/run.sh` on macOS to check the engine's fulfilment policy for verified, revoked and upgraded products and the expected sample identifiers and subscription group. This does not create transactions. To check a StoreKitTest session in Xcode, add `modules/app_store/tests/check_configuration.m` to an XCTest target linked with StoreKitTest and include Products.storekit in the test bundle's resources. A loaded configuration alone cannot establish that purchases work.
