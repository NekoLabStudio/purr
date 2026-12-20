import Foundation
import StoreKit

@main
enum StoreChecks {
	@MainActor
	static func main() throws {
		guard #available(macOS 12.0, *) else { return }
		for type in [Product.ProductType.nonConsumable, .autoRenewable, .consumable, .nonRenewable] {
			let policy = StoreDelivery(type)
			let manual = type == .consumable || type == .nonRenewable
			precondition(policy == (manual ? .manual : .automatic))
			for verified in [false, true] {
				for revoked in [false, true] {
					for upgraded in [false, true] {
						let grant = policy.grantsAccess(verified: verified, revoked: revoked, upgraded: upgraded)
						precondition(grant == (verified && !manual && !revoked && !upgraded))
					}
				}
			}
		}
		let now = Date(timeIntervalSince1970: 1000)
		precondition(subscriptionRecheck([], now: now) == nil)
		precondition(subscriptionRecheck([now + 300, now + 10], now: now) == 11)
		precondition(subscriptionRecheck([now - 1], now: now) == 60)
		precondition(subscriptionRecheck([now - 1, now + 3], now: now) == 4)
		precondition(subscriptionRecheck([now + 2_000_000], now: now) == 86400)
		let url = URL(fileURLWithPath: CommandLine.arguments[1])
		let data = try Data(contentsOf: url)
		let catalogue = try JSONSerialization.jsonObject(with: data) as! [String: Any]
		var items = catalogue["products"] as! [[String: Any]]
		items += catalogue["nonRenewingSubscriptions"] as! [[String: Any]]
		for group in catalogue["subscriptionGroups"] as! [[String: Any]] {
			for item in group["subscriptions"] as! [[String: Any]] {
				precondition(item["subscriptionGroupID"] as? String == group["id"] as? String)
				items.append(item)
			}
		}
		precondition(Set(items.compactMap { $0["productID"] as? String }) == ["monthly", "unlock", "pass", "coins"])
		precondition(Set(items.compactMap { $0["type"] as? String }) == ["RecurringSubscription", "NonConsumable", "NonRenewingSubscription", "Consumable"])
		print("StoreKit fulfilment and sample catalogue checks passed")
	}
}
