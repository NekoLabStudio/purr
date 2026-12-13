import Foundation
import StoreKit
#if os(visionOS)
import UIKit
#endif

@MainActor
@objc(PurrStoreKit)
public final class PurrStoreKit: NSObject {
	private static var productIDs: [String] = []
	private static var prices: [String: String] = [:]
	private static var changed: (([String], [String: String]) -> Void)?
	private static var refreshID = 0
	private static var updates: Task<Void, Never>?

	// Only an App Store or TestFlight copy can buy anything. On a Mac, a copy from elsewhere has no
	// receipt, and asking StoreKit there would ask the player to sign in to the App Store.
	@objc public static func isAvailable() -> Bool {
		return supportsStoreKit() && paymentsAllowed()
	}

	private static func paymentsAllowed() -> Bool {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *) else { return false }
		return AppStore.canMakePayments
	}

	private static func supportsStoreKit() -> Bool {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *) else {
			return false
		}
		#if os(macOS)
		guard let receipt = Bundle.main.appStoreReceiptURL, FileManager.default.fileExists(atPath: receipt.path) else {
			return false
		}
		#endif
		return true
	}

	// Loads what the player owns and the products' prices, then calls handler, and again whenever
	// either changes (a purchase on another device, a refund, Ask to Buy approved).
	@objc public static func start(_ ids: [String], changed handler: @escaping ([String], [String: String]) -> Void) {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), supportsStoreKit() else {
			return
		}
		refreshID += 1
		prices.removeAll()
		productIDs = ids
		changed = handler
		Task { await refresh() }
		guard updates == nil else { return }
		updates = Task {
			for await update in Transaction.updates {
				guard case .verified(let transaction) = update, transaction.productType == .nonConsumable,
					productIDs.contains(transaction.productID) else { continue }
				await transaction.finish()
				await refresh()
			}
		}
	}

	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func owned() async -> [String] {
		var ids: [String] = []
		for await entitlement in Transaction.currentEntitlements {
			if case .verified(let transaction) = entitlement, transaction.productType == .nonConsumable, transaction.revocationDate == nil, productIDs.contains(transaction.productID) {
				ids.append(transaction.productID)
			}
		}
		return ids
	}

	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func refresh() async {
		refreshID += 1
		let request = refreshID
		let ids = await owned()
		guard request == refreshID else { return }
		if prices.isEmpty, let products = try? await Product.products(for: productIDs) {
			guard request == refreshID else { return }
			for product in products where product.type == .nonConsumable {
				prices[product.id] = product.displayPrice
			}
		}
		guard request == refreshID else { return }
		changed?(ids, prices)
	}

	private static func finish(_ done: @escaping (String, String) -> Void, _ error: String, _ message: String) {
		done(error, message)
	}

	// Calls done with an empty error when bought, or "cancelled", "pending", "unavailable" or
	// "failed" and a message.
	@objc public static func purchase(_ id: String, done: @escaping (String, String) -> Void) {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), isAvailable() else {
			done("unavailable", "The App Store is unavailable.")
			return
		}
		Task {
			do {
				guard let product = try await Product.products(for: [id]).first, product.type == .nonConsumable else {
					finish(done, "unavailable", "The App Store doesn't sell \(id).")
					return
				}
				#if os(visionOS)
				guard let scene = UIApplication.shared.connectedScenes.compactMap({ $0 as? UIWindowScene }).first(where: { $0.activationState == .foregroundActive }) else {
					finish(done, "failed", "There's no window to confirm the purchase in.")
					return
				}
				let result = try await product.purchase(confirmIn: scene)
				#else
				let result = try await product.purchase()
				#endif
				switch result {
				case .success(let verification):
					guard case .verified(let transaction) = verification, transaction.productID == id, transaction.revocationDate == nil else {
						finish(done, "failed", "The App Store couldn't verify the purchase.")
						return
					}
					await transaction.finish()
					await refresh()
					finish(done, "", "")
				case .userCancelled:
					finish(done, "cancelled", "The player cancelled the purchase.")
				case .pending:
					finish(done, "pending", "The purchase is waiting for approval (Ask to Buy, say).")
				@unknown default:
					finish(done, "failed", "The App Store gave an answer this version of Purr doesn't know.")
				}
			} catch {
				finish(done, "failed", error.localizedDescription)
			}
		}
	}

	@objc public static func restore(_ done: @escaping (String, String) -> Void) {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), supportsStoreKit() else {
			done("unavailable", "The App Store is unavailable.")
			return
		}
		Task {
			do {
				try await AppStore.sync()
				await refresh()
				finish(done, "", "")
			} catch StoreKitError.userCancelled {
				finish(done, "cancelled", "The player cancelled signing in to the App Store.")
			} catch {
				finish(done, "failed", error.localizedDescription)
			}
		}
	}
}
