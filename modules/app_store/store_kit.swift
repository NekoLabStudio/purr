import Foundation
import StoreKit
#if os(iOS) || os(visionOS) || os(tvOS)
import UIKit
#elseif os(macOS)
import AppKit
#endif

// Keep fulfilment decisions independent of UI and catalogue availability.
@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
enum StoreDelivery {
	case automatic, manual, unsupported

	init(_ type: Product.ProductType) {
		switch type {
		case .nonConsumable, .autoRenewable: self = .automatic
		case .consumable, .nonRenewable: self = .manual
		default: self = .unsupported
		}
	}

	func grantsAccess(verified: Bool, revoked: Bool, upgraded: Bool) -> Bool {
		return self == .automatic && verified && !revoked && !upgraded
	}
}

// A current entitlement can outlive its nominal expiry during billing
// grace. Ask StoreKit again without spinning on a date in the past.
func subscriptionRecheck(_ expirations: [Date], now: Date) -> TimeInterval? {
	return expirations.map { date in
		let remaining = date.timeIntervalSince(now)
		return remaining > 0 ? min(remaining + 1, 86400) : 60
	}.min()
}

@MainActor
@objc(PurrStoreKit)
public final class PurrStoreKit: NSObject {
	private static var productIDs: [String] = []
	private static var catalogueTask: Task<Void, Never>?
	private static var changed: (([[String: String]], String, String) -> Void)?
	private static var event: (([String: String], String, String) -> Void)?
	private static var recovery: Task<Void, Never>?
	private static var finishing: Set<UInt64> = []
	private static var refreshID = 0
	private static var updates: Task<Void, Never>?
	private static var statusUpdates: Task<Void, Never>?
	private static var expiry: Task<Void, Never>?
	private static var activation: NSObjectProtocol?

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

	@objc public static func stop() {
		refreshID += 1
		catalogueTask?.cancel()
		catalogueTask = nil
		recovery?.cancel()
		recovery = nil
		event = nil
		updates?.cancel()
		updates = nil
		statusUpdates?.cancel()
		statusUpdates = nil
		expiry?.cancel()
		expiry = nil
		if let activation { NotificationCenter.default.removeObserver(activation) }
		activation = nil
		changed = nil
		productIDs = []
	}

	// A slow or failed catalogue request must never delay local entitlement delivery.
	@objc public static func start(_ ids: [String], entitlements handler: @escaping ([[String: String]], String, String) -> Void,
			transaction: @escaping ([String: String], String, String) -> Void,
			productsLoaded: @escaping ([[String: String]], String, String) -> Void) {
		refreshID += 1
		catalogueTask?.cancel()
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), supportsStoreKit() else {
			stop()
			handler([], "unavailable", "The App Store is unavailable.")
			productsLoaded([], "unavailable", "The App Store is unavailable.")
			return
		}
		productIDs = ids
		changed = handler
		event = transaction
		Task { await refresh() }
		catalogueTask = Task {
			do {
				let products = try await Product.products(for: ids)
				guard !Task.isCancelled else { return }
				var found: [[String: String]] = []
				for product in products {
					var info = [
						"type": productType(product.type),
						"product_id": product.id,
						"display_name": product.displayName,
						"description": product.description,
						"display_price": product.displayPrice,
						"price": NSDecimalNumber(decimal: product.price).stringValue,
						"currency_code": product.priceFormatStyle.currencyCode
					]
					if let subscription = product.subscription {
						info["group_id"] = subscription.subscriptionGroupID
						info["period"] = String(subscription.subscriptionPeriod.value)
						info["period_unit"] = unit(subscription.subscriptionPeriod.unit)
					}
					found.append(info)
				}
				if found.count == Set(ids).count {
					productsLoaded(found, "", "")
				} else {
					productsLoaded(found, "unavailable", "Some products are unavailable.")
				}
			} catch {
				guard !Task.isCancelled else { return }
				productsLoaded([], "failed", error.localizedDescription)
			}
		}
		recovery?.cancel()
		recovery = Task {
			for await result in Transaction.unfinished {
				guard !Task.isCancelled else { return }
				await received(result)
			}
		}
		guard updates == nil else { return }
		#if os(macOS)
		let active = NSApplication.didBecomeActiveNotification
		#else
		let active = UIApplication.didBecomeActiveNotification
		#endif
		activation = NotificationCenter.default.addObserver(forName: active, object: nil, queue: .main) { _ in
			Task { @MainActor in await refresh() }
		}
		statusUpdates = Task {
			for await _ in Product.SubscriptionInfo.Status.updates {
				guard !Task.isCancelled else { return }
				await refresh()
			}
		}
		updates = Task {
			for await update in Transaction.updates {
				guard !Task.isCancelled else { return }
				await received(update)
			}
		}
	}

	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func received(_ result: VerificationResult<Transaction>) async {
		guard productIDs.contains(result.unsafePayloadValue.productID) else { return }
		guard case .verified(let transaction) = result else {
			event?([:], "unverified", "The App Store couldn't verify a transaction update.")
			return
		}
		event?(details(transaction), "", "")
		await completeRestorable(transaction)
	}

	// Consumables and non-renewing passes need the game's durable fulfilment ledger.
	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func completeRestorable(_ transaction: Transaction) async {
		if StoreDelivery(transaction.productType) == .automatic {
			await transaction.finish()
		}
		await refresh()
	}

	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func unit(_ unit: Product.SubscriptionPeriod.Unit) -> String {
		switch unit {
		case .day: return "day"
		case .week: return "week"
		case .month: return "month"
		case .year: return "year"
		@unknown default: return "unknown"
		}
	}

	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func refresh() async {
		guard changed != nil else { return }
		refreshID += 1
		let request = refreshID
		var entries: [[String: String]] = []
		var unverified = false
		var expirations: [Date] = []
		for await entitlement in Transaction.currentEntitlements {
			guard request == refreshID else { return }
			guard productIDs.contains(entitlement.unsafePayloadValue.productID) else { continue }
			guard case .verified(let transaction) = entitlement else {
				unverified = true
				continue
			}
			if StoreDelivery(transaction.productType).grantsAccess(verified: true, revoked: transaction.revocationDate != nil, upgraded: transaction.isUpgraded) {
				entries.append(details(transaction))
				if transaction.productType == .autoRenewable, let date = transaction.expirationDate {
					expirations.append(date)
				}
			}
		}
		guard request == refreshID else { return }
		expiry?.cancel()
		expiry = nil
		if let delay = subscriptionRecheck(expirations, now: Date()) {
			expiry = Task {
				do {
					try await Task.sleep(nanoseconds: UInt64(delay * 1_000_000_000))
				} catch { return }
				guard request == refreshID else { return }
				await refresh()
			}
		}
		if unverified {
			changed?(entries, "unverified", "The App Store couldn't verify all entitlements.")
		} else {
			changed?(entries, "", "")
		}
	}

	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func productType(_ type: Product.ProductType) -> String {
		switch type {
		case .nonConsumable: return "non_consumable"
		case .consumable: return "consumable"
		case .autoRenewable: return "auto_renewable"
		case .nonRenewable: return "non_renewing"
		default: return "unknown"
		}
	}

	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func details(_ transaction: Transaction) -> [String: String] {
		var entry = [
			"product_id": transaction.productID,
			"type": productType(transaction.productType),
			"quantity": String(transaction.purchasedQuantity),
			"transaction_id": String(transaction.id),
			"original_id": String(transaction.originalID),
			"ownership": transaction.ownershipType.rawValue,
			"purchased_at": String(Int64(transaction.purchaseDate.timeIntervalSince1970 * 1000))
		]
		if let date = transaction.expirationDate {
			entry["expires_at"] = String(Int64(date.timeIntervalSince1970 * 1000))
		}
		if let date = transaction.revocationDate {
			entry["revoked_at"] = String(Int64(date.timeIntervalSince1970 * 1000))
		}
		return entry
	}

	@objc public static func history(_ unfinished: Bool, done: @escaping ([[String: String]], String, String) -> Void) {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), supportsStoreKit() else {
			done([], "unavailable", "The App Store is unavailable.")
			return
		}
		Task {
			var entries: [[String: String]] = []
			var unverified = false
			for await result in (unfinished ? Transaction.unfinished : Transaction.all) {
				guard case .verified(let transaction) = result else {
					unverified = true
					continue
				}
				entries.append(details(transaction))
			}
			if unverified {
				done(entries, "unverified", "The App Store couldn't verify the entire history.")
			} else {
				done(entries, "", "")
			}
		}
	}

	@objc public static func purchase(_ id: String, offer: String, signature: String, done: @escaping ([String: String], String, String) -> Void) {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), isAvailable() else {
			done([:], "unavailable", "The App Store is unavailable.")
			return
		}
		Task {
			do {
				guard let product = try await Product.products(for: [id]).first else {
					done([:], "unavailable", "The App Store doesn't sell \(id).")
					return
				}
				var options: Set<Product.PurchaseOption> = []
				if !signature.isEmpty {
					guard !offer.isEmpty else {
						done([:], "invalid_offer", "A signed offer needs an offer ID.")
						return
					}
					#if compiler(>=6.2)
					let signed = Product.PurchaseOption.promotionalOffer(offer, compactJWS: signature)
					guard !signed.isEmpty else {
						done([:], "invalid_offer", "Invalid offer signature.")
						return
					}
					options.formUnion(signed)
					#else
					done([:], "unsupported", "Signed offers require a newer SDK.")
					return
					#endif
				} else if !offer.isEmpty {
					guard #available(iOS 18.0, macOS 15.0, tvOS 18.0, visionOS 2.0, *),
							let winBack = product.subscription?.winBackOffers.first(where: { $0.id == offer }) else {
						done([:], "invalid_offer", "The win-back offer isn't available.")
						return
					}
					options.insert(.winBackOffer(winBack))
				}
				#if os(visionOS)
				guard let scene = UIApplication.shared.connectedScenes.compactMap({ $0 as? UIWindowScene }).first(where: { $0.activationState == .foregroundActive }) else {
					done([:], "failed", "There's no window to confirm the purchase in.")
					return
				}
				let result = try await product.purchase(confirmIn: scene, options: options)
				#else
				let result = try await product.purchase(options: options)
				#endif
				switch result {
				case .success(let verification):
					guard case .verified(let transaction) = verification, transaction.productID == id, transaction.revocationDate == nil else {
						done([:], "unverified", "The App Store couldn't verify the purchase.")
						return
					}
					await completeRestorable(transaction)
					done(details(transaction), "", "")
				case .userCancelled:
					done([:], "cancelled", "The player cancelled the purchase.")
				case .pending:
					done([:], "pending", "The purchase is waiting for approval (Ask to Buy, say).")
				@unknown default:
					done([:], "failed", "The App Store gave an answer this version of Purr doesn't know.")
				}
			} catch {
				done([:], "failed", error.localizedDescription)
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
				done("", "")
			} catch StoreKitError.userCancelled {
				done("cancelled", "The player cancelled signing in to the App Store.")
			} catch {
				done("failed", error.localizedDescription)
			}
		}
	}
}

extension PurrStoreKit {
	@objc public static func finishTransaction(_ id: String, done: @escaping (String, String) -> Void) {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), supportsStoreKit() else {
			done("unavailable", "The App Store is unavailable.")
			return
		}
		guard let number = UInt64(id), number > 0 else {
			done("invalid_id", "Expected a transaction ID.")
			return
		}
		guard finishing.insert(number).inserted else {
			done("busy", "This transaction is already being finished.")
			return
		}
		Task {
			defer { finishing.remove(number) }
			for await result in Transaction.unfinished {
				guard result.unsafePayloadValue.id == number else { continue }
				guard case .verified(let transaction) = result else {
					done("unverified", "The App Store couldn't verify this transaction.")
					return
				}
				guard StoreDelivery(transaction.productType) == .manual else {
					done("invalid_type", "StoreKit completion for this product is automatic.")
					return
				}
				await transaction.finish()
				done("", "")
				return
			}
			done("not_found", "There is no unfinished transaction with this ID.")
		}
	}

	@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)
	private static func describe(_ offer: Product.SubscriptionOffer, as type: String) -> [String: String] {
		[
			"offer_id": offer.id ?? "",
			"offer_type": type,
			"display_price": offer.displayPrice,
			"period": String(offer.period.value),
			"period_unit": unit(offer.period.unit),
			"period_count": String(offer.periodCount),
			"payment_mode": offer.paymentMode.rawValue
		]
	}

	@objc public static func subscription(_ id: String, offers: Bool, done: @escaping ([[String: String]], String, String) -> Void) {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), supportsStoreKit() else {
			done([], "unavailable", "The App Store is unavailable.")
			return
		}
		Task {
			do {
				guard let info = try await Product.products(for: [id]).first?.subscription else {
					done([], "unavailable", "No auto-renewable subscription found.")
					return
				}
				var entries: [[String: String]] = []
				if offers {
					if let intro = info.introductoryOffer {
						var entry = describe(intro, as: "introductory")
						entry["eligible"] = String(await info.isEligibleForIntroOffer)
						entries.append(entry)
					}
					entries += info.promotionalOffers.map { describe($0, as: "promotional") }
					if #available(iOS 18.0, macOS 15.0, tvOS 18.0, visionOS 2.0, *) {
						entries += info.winBackOffers.map { describe($0, as: "win_back") }
					}
					done(entries, "", "")
					return
				}
				var unverified = false
				for status in try await info.status {
					guard case .verified(let renewal) = status.renewalInfo,
						  case .verified(let transaction) = status.transaction else {
						unverified = true
						continue
					}
					var entry = details(transaction)
					switch status.state {
					case .subscribed: entry["state"] = "subscribed"
					case .expired: entry["state"] = "expired"
					case .inBillingRetryPeriod: entry["state"] = "billing_retry"
					case .inGracePeriod: entry["state"] = "grace_period"
					case .revoked: entry["state"] = "revoked"
					default: entry["state"] = "unknown"
					}
					entry["will_auto_renew"] = String(renewal.willAutoRenew)
					entry["renewal_product_id"] = renewal.autoRenewPreference
					if let date = renewal.gracePeriodExpirationDate {
						entry["grace_expires_at"] = String(Int64(date.timeIntervalSince1970 * 1000))
					}
					if let date = renewal.renewalDate {
						entry["renews_at"] = String(Int64(date.timeIntervalSince1970 * 1000))
					}
					if #available(iOS 18.0, macOS 15.0, tvOS 18.0, visionOS 2.0, *) {
						let data = try JSONEncoder().encode(renewal.eligibleWinBackOfferIDs)
						entry["eligible_win_back_offers"] = String(decoding: data, as: UTF8.self)
					}
					entries.append(entry)
				}
				if unverified {
					done(entries, "unverified", "The App Store couldn't verify all subscription states.")
				} else {
					done(entries, "", "")
				}
			} catch {
				done([], "failed", error.localizedDescription)
			}
		}
	}

	@objc public static func storefront(_ done: @escaping ([String: String], String, String) -> Void) {
		guard #available(macOS 12.0, iOS 15.0, tvOS 15.0, *), supportsStoreKit() else {
			done([:], "unavailable", "The App Store is unavailable.")
			return
		}
		Task {
			guard let store = await Storefront.current else {
				done([:], "unavailable", "No storefront is available.")
				return
			}
			done(["id": store.id, "country_code": store.countryCode], "", "")
		}
	}

	@objc public static func appTransaction(_ done: @escaping ([String: String], String, String) -> Void) {
		guard #available(macOS 13.0, iOS 16.0, tvOS 16.0, *), supportsStoreKit() else {
			done([:], "unavailable", "App transactions are unavailable.")
			return
		}
		Task {
			do {
				guard case .verified(let app) = try await AppTransaction.shared else {
					done([:], "unverified", "The App Store couldn't verify this app.")
					return
				}
				done([
					"bundle_id": app.bundleID,
					"original_version": app.originalAppVersion,
					"purchased_at": String(Int64(app.originalPurchaseDate.timeIntervalSince1970 * 1000)),
					"environment": app.environment.rawValue
				], "", "")
			} catch {
				done([:], "failed", error.localizedDescription)
			}
		}
	}
}

extension PurrStoreKit {
	@objc public static func show(_ action: String, transactionID: String, done: @escaping (String, String) -> Void) {
		#if os(tvOS)
		done("unsupported", "This StoreKit interface isn't available on Apple TV.")
		#else
		guard #available(macOS 12.0, iOS 15.0, *), supportsStoreKit() else {
			done("unavailable", "The App Store is unavailable.")
			return
		}
		Task {
			do {
				#if os(macOS)
				guard let window = NSApp.keyWindow ?? NSApp.mainWindow, let controller = window.contentViewController else {
					done("unavailable", "StoreKit needs an active window.")
					return
				}
				#else
				guard let scene = UIApplication.shared.connectedScenes.compactMap({ $0 as? UIWindowScene }).first(where: {
					$0.activationState == .foregroundActive && $0.keyWindow != nil
				}) else {
					done("unavailable", "StoreKit needs an active window.")
					return
				}
				#endif
				switch action {
				case "review":
					#if os(macOS)
					if #available(macOS 13.0, *) {
						AppStore.requestReview(in: controller)
					} else {
						SKStoreReviewController.requestReview()
					}
					#else
					if #available(iOS 16.0, visionOS 1.0, *) {
						AppStore.requestReview(in: scene)
					} else {
						SKStoreReviewController.requestReview(in: scene)
					}
					#endif
				case "manage":
					#if os(macOS)
					guard let url = URL(string: "https://apps.apple.com/account/subscriptions"), NSWorkspace.shared.open(url) else {
						done("unavailable", "Couldn't open subscription management.")
						return
					}
					#else
					try await AppStore.showManageSubscriptions(in: scene)
					#endif
				case "refund":
					guard let id = UInt64(transactionID), id > 0 else {
						done("invalid_id", "Expected a transaction ID.")
						return
					}
					#if os(macOS)
					let status = try await Transaction.beginRefundRequest(for: id, in: controller)
					#else
					let status = try await Transaction.beginRefundRequest(for: id, in: scene)
					#endif
					switch status {
					case .success: break
					case .userCancelled:
						done("cancelled", "The player cancelled the refund request.")
						return
					@unknown default:
						done("failed", "Unknown refund request status.")
						return
					}
				case "redeem":
					guard #available(macOS 15.0, iOS 16.0, *) else {
						done("unsupported", "Offer codes require a newer system.")
						return
					}
					#if compiler(>=6.4)
					if #available(macOS 27.0, iOS 27.0, visionOS 27.0, *) {
						#if os(macOS)
						let result = try await AppStore.presentOfferCodeRedeemSheet(from: window)
						#else
						guard let controller = scene.keyWindow?.rootViewController else {
							done("unavailable", "No view controller available.")
							return
						}
						let result = try await AppStore.presentOfferCodeRedeemSheet(from: controller)
						#endif
						guard case .verified(let transaction) = result else {
							done("unverified", "Couldn't verify the redeemed transaction.")
							return
						}
						event?(details(transaction), "", "")
						await completeRestorable(transaction)
						done("", "")
						return
					}
					#endif
					#if os(macOS)
					try await AppStore.presentOfferCodeRedeemSheet(from: controller)
					#else
					try await AppStore.presentOfferCodeRedeemSheet(in: scene)
					#endif
				default:
					done("unsupported", "Unknown StoreKit interface.")
					return
				}
				done("", "")
			} catch StoreKitError.userCancelled {
				done("cancelled", "The player cancelled the request.")
			} catch {
				done("failed", error.localizedDescription)
			}
		}
		#endif
	}
}
