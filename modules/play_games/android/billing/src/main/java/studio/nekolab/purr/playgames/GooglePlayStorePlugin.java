package studio.nekolab.purr.playgames;

import android.app.Activity;
import android.content.pm.PackageManager;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import com.android.billingclient.api.AcknowledgePurchaseParams;
import com.android.billingclient.api.BillingClient;
import com.android.billingclient.api.ConsumeParams;
import com.android.billingclient.api.BillingClientStateListener;
import com.android.billingclient.api.BillingFlowParams;
import com.android.billingclient.api.BillingResult;
import com.android.billingclient.api.PendingPurchasesParams;
import com.android.billingclient.api.ProductDetails;
import com.android.billingclient.api.Purchase;
import com.android.billingclient.api.QueryProductDetailsParams;
import com.android.billingclient.api.QueryPurchasesParams;

import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.GodotPlugin;
import org.godotengine.godot.plugin.SignalInfo;
import org.godotengine.godot.plugin.UsedByGodot;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * The Android side of GooglePlayStore: Play Billing for one-time products and subscriptions. Asynchronous methods take a call ID from the C++ side and answer with the
 * "finished" signal (the ID and a Dictionary with "ok", and "error" and "message" when it failed);
 * each "state" snapshot belongs to the catalogue requested by the engine.
 */
public class GooglePlayStorePlugin extends GodotPlugin {
	private static final SignalInfo FINISHED = new SignalInfo("finished", Integer.class, Dictionary.class);

	private static final SignalInfo STATE = new SignalInfo("state", Dictionary.class);
	private final Set<String> subscriptions = new HashSet<>();
	private final Set<String> consumables = new HashSet<>();
	private final Set<String> acknowledging = new HashSet<>();
	private final Set<String> acknowledged = new HashSet<>();
	private final Set<String> consuming = new HashSet<>();
	private final Set<String> consumedTokens = new HashSet<>();
	private final Set<Integer> outstanding = new HashSet<>();
	private final Map<String, Purchase> transactions = new HashMap<>();
	private final Dictionary details = new Dictionary();
	private boolean external;
	private String status = "loading";
	private BillingClient billing;
	private final List<String> productIds = new ArrayList<>();
	private final Map<String, ProductDetails> products = new HashMap<>();
	private final Map<String, String> prices = new HashMap<>();
	private volatile Set<String> owned = java.util.Collections.emptySet();
	private int catalogue;
	private boolean connecting;
	private long nextOwnershipRequest;
	private long appliedOwnershipRequest;
	private String purchasing;
	private int purchaseCallId = -1; // The purchase under way, answered from the purchases listener.

	public GooglePlayStorePlugin(Godot godot) {
		super(godot);
	}

	@NonNull
	@Override
	public String getPluginName() {
		return "PurrStoreAndroid";
	}

	@NonNull
	@Override
	public Set<SignalInfo> getPluginSignals() {
		Set<SignalInfo> signals = new HashSet<>();
		signals.add(FINISHED);
		signals.add(STATE);
		return signals;
	}

	private void finish(int callId, @Nullable String error, @Nullable String message) {
		if (!outstanding.remove(callId)) {
			return;
		}
		Dictionary result = new Dictionary();
		result.put("ok", error == null);
		if (error != null) {
			result.put("error", error);
			result.put("message", message != null ? message : error);
		}
		emitSignal(FINISHED.getName(), callId, result);
	}

	private void changed() {
		// Recompute from all tokens. A suspension may revoke one of several grants.
		owned = Entitlements.active(transactions.values(), consumables);
		Dictionary nowOwned = new Dictionary();
		for (String id : owned) {
			nowOwned.put(id, true);
		}
		Dictionary nowPrices = new Dictionary();
		for (Map.Entry<String, String> price : prices.entrySet()) {
			nowPrices.put(price.getKey(), price.getValue());
		}
		Dictionary state = new Dictionary();
		state.put("catalogue", catalogue);
		state.put("owned", nowOwned);
		state.put("prices", nowPrices);
		state.put("status", status);
		Dictionary catalogueView = new Dictionary();
		catalogueView.putAll(details);
		state.put("details", catalogueView);
		Dictionary records = new Dictionary();
		for (Purchase purchase : transactions.values()) {
			Dictionary entry = new Dictionary();
			entry.put("products", purchase.getProducts().toArray());
			entry.put("quantity", purchase.getQuantity());
			entry.put("time", purchase.getPurchaseTime());
			entry.put("pending", purchase.getPurchaseState() == Purchase.PurchaseState.PENDING);
			entry.put("acknowledged", purchase.isAcknowledged() || acknowledged.contains(purchase.getPurchaseToken()));
			entry.put("renewing", purchase.isAutoRenewing());
			entry.put("suspended", purchase.isSuspended());
			var identifiers = purchase.getAccountIdentifiers();
			if (identifiers != null && identifiers.getObfuscatedAccountId() != null) {
				entry.put("account_id", identifiers.getObfuscatedAccountId());
			}
			if (purchase.getOrderId() != null) {
				entry.put("order_id", purchase.getOrderId());
			}
			records.put(purchase.getPurchaseToken(), entry);
		}
		state.put("transactions", records);
		emitSignal(STATE.getName(), state);
	}

	// Only a device with Google Play's store can buy anything.
	@UsedByGodot
	public boolean isAvailable() {
		Activity activity = getActivity();
		if (activity == null) {
			return false;
		}
		try {
			return activity.getPackageManager().getApplicationInfo("com.android.vending", 0).enabled;
		} catch (PackageManager.NameNotFoundException e) {
			return false;
		}
	}

	// Connects to Play Billing and loads the products' prices and what the player owns.
	@UsedByGodot
	public void catalogue(int generation, String[] items, String[] repeatable, String[] plans, boolean backend) {
		runOnHostThread(() -> {
			catalogue = generation;
			priceRequest++;
			external = backend;
			subscriptions.clear();
			consumables.clear();
			java.util.Collections.addAll(subscriptions, plans);
			java.util.Collections.addAll(consumables, repeatable);
			connect(items);
		});
	}

	private void connect(String[] ids) {
		Activity activity = getActivity();
		status = "loading";
		details.clear();
		transactions.clear();
		owned = java.util.Collections.emptySet();
		products.clear();
		prices.clear();
		productIds.clear();
		for (String id : ids) {
			productIds.add(id);
		}
		productIds.addAll(consumables);
		productIds.addAll(subscriptions);
		if (activity == null || !isAvailable()) {
			status = "unavailable";
			changed();
			return;
		}
		if (billing != null) {
			if (!connecting) {
				loadProducts();
				loadPurchases(-1);
			}
			return;
		}
		connecting = true;
		billing = BillingClient.newBuilder(activity)
				.setListener(this::purchasesUpdated)
				.enablePendingPurchases(PendingPurchasesParams.newBuilder().enableOneTimeProducts().enablePrepaidPlans().build())
				.enableAutoServiceReconnection()
				.build();
		billing.startConnection(new BillingClientStateListener() {
			@Override
			public void onBillingSetupFinished(@NonNull BillingResult result) {
				connecting = false;
				if (billing == null) {
					return;
				}
				if (result.getResponseCode() == BillingClient.BillingResponseCode.OK) {
					loadProducts();
					loadPurchases(-1);
				} else {
					billing.endConnection();
					billing = null;
					status = "failed";
					changed();
				}
			}

			@Override
			public void onBillingServiceDisconnected() {
				status = "unavailable";
				changed();
			}
		});
	}

	@Override
	public void onMainResume() {
		if (billing != null && !connecting) {
			loadProducts();
			loadPurchases(-1);
		}
	}

	@Override
	public void onMainDestroy() {
		catalogue++;
		for (int id : new HashSet<>(outstanding)) {
			finish(id, "cancelled", null);
		}
		if (billing != null) {
			billing.endConnection();
			billing = null;
		}
		purchaseCallId = -1;
	}

	private static Dictionary price(String display, String currency, long micros) {
		Dictionary line = new Dictionary();
		line.put("price", display);
		line.put("currency", currency);
		line.put("micros", micros);
		return line;
	}

	private void describe(ProductDetails product) {
		String id = product.getProductId();
		products.put(id, product);
		Dictionary entry = new Dictionary();
		entry.put("available", true);
		entry.put("name", product.getName());
		entry.put("description", product.getDescription());
		entry.put("type", product.getProductType());
		ArrayList<Dictionary> offers = new ArrayList<>();
		var oneTime = product.getOneTimePurchaseOfferDetailsList();
		if (oneTime != null) {
			for (var offer : oneTime) {
				var line = price(offer.getFormattedPrice(), offer.getPriceCurrencyCode(), offer.getPriceAmountMicros());
				if (offer.getOfferToken() != null) {
					line.put("token", offer.getOfferToken());
				}
				if (offer.getPurchaseOptionId() != null) {
					line.put("option", offer.getPurchaseOptionId());
				}
				if (offer.getOfferId() != null) {
					line.put("offer", offer.getOfferId());
				}
				line.put("tags", offer.getOfferTags().toArray());
				if (offer.getFullPriceMicros() != null) {
					line.put("full_price_micros", offer.getFullPriceMicros());
				}
				var window = offer.getValidTimeWindow();
				if (window != null) {
					if (window.getStartTimeMillis() != null) {
						line.put("start_ms", window.getStartTimeMillis());
					}
					if (window.getEndTimeMillis() != null) {
						line.put("end_ms", window.getEndTimeMillis());
					}
				}
				var limit = offer.getLimitedQuantityInfo();
				if (limit != null) {
					line.put("maximum_quantity", limit.getMaximumQuantity());
					line.put("remaining_quantity", limit.getRemainingQuantity());
				}
				var rental = offer.getRentalDetails();
				if (rental != null) {
					line.put("rental_period", rental.getRentalPeriod());
					if (rental.getRentalExpirationPeriod() != null) {
						line.put("rental_expiration", rental.getRentalExpirationPeriod());
					}
				}
				var preorder = offer.getPreorderDetails();
				if (preorder != null) {
					line.put("presale_end_ms", preorder.getPreorderPresaleEndTimeMillis());
					line.put("release_ms", preorder.getPreorderReleaseTimeMillis());
				}
				offers.add(line);
			}
		}
		var standard = product.getOneTimePurchaseOfferDetails();
		if (standard != null) {
			prices.put(id, standard.getFormattedPrice());
		}
		var plans = product.getSubscriptionOfferDetails();
		if (plans != null) {
			for (var plan : plans) {
				Dictionary offer = new Dictionary();
				offer.put("token", plan.getOfferToken());
				offer.put("base_plan", plan.getBasePlanId());
				offer.put("tags", plan.getOfferTags().toArray());
				var instalments = plan.getInstallmentPlanDetails();
				if (instalments != null) {
					offer.put("payments", instalments.getInstallmentPlanCommitmentPaymentsCount());
					offer.put("renewal_payments", instalments.getSubsequentInstallmentPlanCommitmentPaymentsCount());
				}
				if (plan.getOfferId() != null) {
					offer.put("offer", plan.getOfferId());
				}
				ArrayList<Dictionary> phases = new ArrayList<>();
				for (var phase : plan.getPricingPhases().getPricingPhaseList()) {
					var line = price(phase.getFormattedPrice(), phase.getPriceCurrencyCode(), phase.getPriceAmountMicros());
					line.put("period", phase.getBillingPeriod());
					line.put("cycles", phase.getBillingCycleCount());
					line.put("recurrence", phase.getRecurrenceMode());
					phases.add(line);
				}
				offer.put("phases", phases.toArray());
				offers.add(offer);
			}
		}
		entry.put("offers", offers.toArray());
		details.put(id, entry);
	}

	private int priceRequest;

	private void loadProducts() {
		final int request = ++priceRequest;
		for (boolean plans : new boolean[]{false, true}) {
			String type = plans ? BillingClient.ProductType.SUBS : BillingClient.ProductType.INAPP;
			List<String> list = new ArrayList<>();
			for (String id : productIds) {
				if (subscriptions.contains(id) == plans && !id.isEmpty()) {
					list.add(id);
				}
			}
			for (int i = 0; i < list.size(); i += 20) {
				var batch = new ArrayList<>(list.subList(i, Math.min(i + 20, list.size())));
				List<QueryProductDetailsParams.Product> query = new ArrayList<>();
				for (String id : batch) {
					query.add(QueryProductDetailsParams.Product.newBuilder().setProductId(id).setProductType(type).build());
				}
				billing.queryProductDetailsAsync(QueryProductDetailsParams.newBuilder().setProductList(query).build(), (result, response) ->
						runOnHostThread(() -> {
							if (request != priceRequest || billing == null) {
								return;
							}
							for (var item : batch) {
								products.remove(item);
								prices.remove(item);
								details.remove(item);
							}
							if (result.getResponseCode() == BillingClient.BillingResponseCode.OK) {
								for (var missing : response.getUnfetchedProductList()) {
									Dictionary entry = new Dictionary();
									entry.put("available", false);
									entry.put("type", missing.getProductType());
									entry.put("status_code", missing.getStatusCode());
									details.put(missing.getProductId(), entry);
								}
								for (ProductDetails product : response.getProductDetailsList()) {
									describe(product);
								}
							}
							changed();
						}));
			}
		}
	}

	private void loadPurchases(int callId) {
		loadPurchases(callId, null);
	}

	// Publish one complete snapshot. A failed second query cannot revoke valid first-query items.
	private void loadPurchases(int callId, @Nullable String expectedProduct) {
		query(callId, expectedProduct, ++nextOwnershipRequest, catalogue, false, new ArrayList<>());
	}

	private void query(int id, String expected, long request, int generation, boolean plans, List<Purchase> all) {
		String type = plans ? BillingClient.ProductType.SUBS : BillingClient.ProductType.INAPP;
		var params = QueryPurchasesParams.newBuilder().setProductType(type);
		if (plans) {
			params.includeSuspendedSubscriptions(true);
		}
		billing.queryPurchasesAsync(params.build(), (result, purchases) ->
				runOnHostThread(() -> {
					if (generation != catalogue || request <= appliedOwnershipRequest || billing == null) {
						if (id >= 0) {
							finish(id, "superseded", null);
						}
						return;
					}
					if (result.getResponseCode() != BillingClient.BillingResponseCode.OK) {
						appliedOwnershipRequest = request;
						status = "failed";
						changed();
						if (id >= 0) {
							finish(id, "failed", result.getDebugMessage());
						}
						return;
					}
					all.addAll(purchases);
					if (!plans && !subscriptions.isEmpty()) {
						query(id, expected, request, generation, true, all);
						return;
					}
					appliedOwnershipRequest = request;
					transactions.clear();
					for (Purchase purchase : all) {
						keep(purchase);
					}
					status = "ready";
					changed();
					if (id >= 0) {
						finish(id, expected == null || owned.contains(expected) ? null : "not_owned", null);
					}
				}));
	}

	private void keep(Purchase purchase) {
		if (!productIds.containsAll(purchase.getProducts())) {
			return;
		}
		String token = purchase.getPurchaseToken();
		if (consumedTokens.contains(token)) {
			return;
		}
		if (purchase.getPurchaseState() == Purchase.PurchaseState.PENDING) {
			transactions.putIfAbsent(token, purchase);
			return;
		}
		if (purchase.getPurchaseState() != Purchase.PurchaseState.PURCHASED) {
			return;
		}
		transactions.put(token, purchase);
		if (purchase.isSuspended() || !java.util.Collections.disjoint(consumables, purchase.getProducts())) {
			return;
		}
		if (!external && !purchase.isAcknowledged() && !acknowledged.contains(token) && acknowledging.add(token)) {
			billing.acknowledgePurchase(AcknowledgePurchaseParams.newBuilder().setPurchaseToken(token).build(), result ->
					runOnHostThread(() -> {
						acknowledging.remove(token);
						if (result.getResponseCode() == BillingClient.BillingResponseCode.OK) {
							acknowledged.add(token);
							changed();
						}
					}));
		}
	}

	@UsedByGodot
	public void consume(int id, String token) {
		runOnHostThread(() -> {
			outstanding.add(id);
			var item = transactions.get(token);
			if (billing == null || item == null || item.getPurchaseState() != Purchase.PurchaseState.PURCHASED
					|| !consumables.containsAll(item.getProducts()) || !consuming.add(token)) {
				finish(id, "invalid_purchase", null);
				return;
			}
			billing.consumeAsync(ConsumeParams.newBuilder().setPurchaseToken(token).build(), (result, consumed) ->
					runOnHostThread(() -> {
						consuming.remove(token);
						if (result.getResponseCode() == BillingClient.BillingResponseCode.OK) {
							consumedTokens.add(token);
							transactions.remove(token);
							appliedOwnershipRequest = nextOwnershipRequest;
							changed();
							finish(id, null, null);
							if (billing != null) {
								loadPurchases(-1);
							}
						} else {
							finish(id, "consume_failed", result.getDebugMessage());
						}
					}));
		});
	}

	@UsedByGodot
	public void purchase(int callId, String productId) {
		purchaseOffer(callId, productId, "", "", 0, "");
	}

	@UsedByGodot
	public void purchaseOffer(int id, String productId, String token, String oldToken, int mode, String account) {
		runOnHostThread(() -> {
			outstanding.add(id);
			try {
				buy(id, productId, token, oldToken, mode, account);
			} catch (IllegalArgumentException | IllegalStateException invalid) {
				if (purchaseCallId == id) {
					purchaseCallId = -1;
				}
				finish(id, "invalid_offer", invalid.getMessage());
			}
		});
	}

	private void buy(int callId, String productId, String token, String oldToken, int mode, String account) {
		Activity activity = getActivity();
		ProductDetails product = products.get(productId);
		if (activity == null || billing == null || product == null) {
			finish(callId, "unavailable", "Google Play doesn't sell " + productId + " (or hasn't said so yet).");
			return;
		}
		if (purchaseCallId >= 0) {
			finish(callId, "failed", "Another purchase is already under way.");
			return;
		}
		List<BillingFlowParams.ProductDetailsParams> list = new ArrayList<>();
		var item = BillingFlowParams.ProductDetailsParams.newBuilder().setProductDetails(product);
		if (!token.isEmpty()) {
			item.setOfferToken(token);
		} else if (subscriptions.contains(productId)) {
			finish(callId, "offer_required", null);
			return;
		}
		if (!oldToken.isEmpty()) {
			var old = transactions.get(oldToken);
			if (old == null || old.getProducts().size() != 1 || !subscriptions.contains(productId)
					|| !subscriptions.contains(old.getProducts().get(0)) || old.getPurchaseState() != Purchase.PurchaseState.PURCHASED
					|| mode < 1 || mode > 6) {
				finish(callId, "invalid_replacement", null);
				return;
			}
			item.setSubscriptionProductReplacementParams(
					BillingFlowParams.ProductDetailsParams.SubscriptionProductReplacementParams.newBuilder()
							.setOldProductId(old.getProducts().get(0)).setReplacementMode(mode).build());
		}
		list.add(item.build());
		var flow = BillingFlowParams.newBuilder().setProductDetailsParamsList(list);
		if (!account.isEmpty()) {
			flow.setObfuscatedAccountId(account);
		}
		if (!oldToken.isEmpty()) {
			flow.setSubscriptionUpdateParams(BillingFlowParams.SubscriptionUpdateParams.newBuilder()
					.setOldPurchaseToken(oldToken).build());
		}
		purchasing = productId;
		purchaseCallId = callId;
		BillingResult result = billing.launchBillingFlow(activity, flow.build());
		if (result.getResponseCode() != BillingClient.BillingResponseCode.OK) {
			purchaseCallId = -1;
			if (result.getResponseCode() == BillingClient.BillingResponseCode.ITEM_ALREADY_OWNED) {
				loadPurchases(callId, productId);
			} else {
				finish(callId, "failed", result.getDebugMessage());
			}
		}
	}

	// Purchases from the purchase flow, and from outside the game (a pending one completing).
	private void purchasesUpdated(@NonNull BillingResult result, @Nullable List<Purchase> purchases) {
		runOnHostThread(() -> {
			if (billing == null) {
				return;
			}
			int callId = purchaseCallId;
			int code = result.getResponseCode();
			boolean pending = false;
			boolean matched = false;
			boolean purchased = false;
			if (code == BillingClient.BillingResponseCode.OK && purchases != null) {
				for (Purchase purchase : purchases) {
					if (callId >= 0 && purchase.getProducts().contains(purchasing)) {
						matched = true;
						purchased = purchase.getPurchaseState() == Purchase.PurchaseState.PURCHASED && !purchase.isSuspended();
						pending = purchase.getPurchaseState() == Purchase.PurchaseState.PENDING;
					}
					keep(purchase);
				}
				// The listener only supplies changed products. Refresh the full list
				// if a query for the other products was still in flight.
				if (!purchases.isEmpty() && nextOwnershipRequest > appliedOwnershipRequest) {
					appliedOwnershipRequest = nextOwnershipRequest;
					loadPurchases(-1);
				}
				changed();
				if (!matched && !purchases.isEmpty()) {
					return; // An unrelated pending transaction completed.
				}
			}
			if (callId < 0) {
				return;
			}
			purchaseCallId = -1;
			if (code == BillingClient.BillingResponseCode.ITEM_ALREADY_OWNED) {
				loadPurchases(callId, purchasing);
			} else if (code == BillingClient.BillingResponseCode.OK && matched) {
				if (pending) {
					finish(callId, "pending", "The purchase is waiting for payment.");
				} else if (purchased) {
					finish(callId, null, null);
				} else {
					finish(callId, "failed", "Google Play did not confirm the purchase.");
				}
			} else if (code == BillingClient.BillingResponseCode.USER_CANCELED) {
				finish(callId, "cancelled", "The player cancelled the purchase.");
			} else {
				finish(callId, "failed", result.getDebugMessage());
			}
		});
	}

	@UsedByGodot
	public void manageSubscription(int id, String product) {
		runOnHostThread(() -> {
			outstanding.add(id);
			Activity activity = getActivity();
			if (activity == null) {
				finish(id, "unavailable", null);
				return;
			}
			var url = android.net.Uri.parse("https://play.google.com/store/account/subscriptions").buildUpon();
			if (!product.isEmpty()) {
				url.appendQueryParameter("sku", product).appendQueryParameter("package", activity.getPackageName());
			}
			try {
				activity.startActivity(new android.content.Intent(android.content.Intent.ACTION_VIEW, url.build()));
				finish(id, null, null);
			} catch (android.content.ActivityNotFoundException e) {
				finish(id, "unavailable", e.getMessage());
			}
		});
	}

	@UsedByGodot
	public void restore(int callId) {
		runOnHostThread(() -> restorePurchases(callId));
	}

	private void restorePurchases(int callId) {
		outstanding.add(callId);
		if (billing == null) {
			finish(callId, "unavailable", "Google Play's store isn't connected.");
			return;
		}
		loadPurchases(callId);
	}

	@UsedByGodot
	public boolean owns(String productId) {
		return owned.contains(productId);
	}
}
