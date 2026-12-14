package studio.nekolab.purr.playgames;

import android.app.Activity;
import android.content.pm.PackageManager;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import com.android.billingclient.api.AcknowledgePurchaseParams;
import com.android.billingclient.api.BillingClient;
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
 * The Android side of GooglePlayStore: Play Billing for one-time products the player
 * keeps (DLC, expansions). Asynchronous methods take a call ID from the C++ side and answer with the
 * "finished" signal (the ID and a Dictionary with "ok", and "error" and "message" when it failed);
 * what the player owns and the prices arrive with "changed".
 */
public class GooglePlayStorePlugin extends GodotPlugin {
	private static final SignalInfo FINISHED = new SignalInfo("finished", Integer.class, Dictionary.class);
	private static final SignalInfo CHANGED = new SignalInfo("changed", Dictionary.class, Dictionary.class);

	private BillingClient billing;
	private final List<String> productIds = new ArrayList<>();
	private final Map<String, ProductDetails> products = new HashMap<>();
	private final Map<String, String> prices = new HashMap<>();
	private final Set<String> owned = new HashSet<>();
	private int catalogue;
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
		signals.add(CHANGED);
		return signals;
	}

	private void finish(int callId, @Nullable String error, @Nullable String message) {
		Dictionary result = new Dictionary();
		result.put("ok", error == null);
		if (error != null) {
			result.put("error", error);
			result.put("message", message != null ? message : error);
		}
		emitSignal(FINISHED.getName(), callId, result);
	}

	private void changed() {
		Dictionary nowOwned = new Dictionary();
		for (String id : owned) {
			nowOwned.put(id, true);
		}
		Dictionary nowPrices = new Dictionary();
		for (Map.Entry<String, String> price : prices.entrySet()) {
			nowPrices.put(price.getKey(), price.getValue());
		}
		emitSignal(CHANGED.getName(), nowOwned, nowPrices);
	}

	// Only a device with Google Play's store can buy anything.
	@UsedByGodot
	public boolean isAvailable() {
		Activity activity = getActivity();
		if (activity == null) {
			return false;
		}
		try {
			activity.getPackageManager().getPackageInfo("com.android.vending", 0);
			return true;
		} catch (PackageManager.NameNotFoundException e) {
			return false;
		}
	}

	// Connects to Play Billing and loads the products' prices and what the player owns.
	@UsedByGodot
	public void start(String[] ids) {
		runOnHostThread(() -> connect(ids));
	}

	private void connect(String[] ids) {
		Activity activity = getActivity();
		if (activity == null) {
			return;
		}
		catalogue++;
		owned.clear();
		products.clear();
		prices.clear();
		productIds.clear();
		for (String id : ids) {
			productIds.add(id);
		}
		if (billing != null) {
			if (billing.isReady()) {
				loadProducts();
				loadPurchases(-1);
			}
			return;
		}
		billing = BillingClient.newBuilder(activity)
				.setListener(this::purchasesUpdated)
				.enablePendingPurchases(PendingPurchasesParams.newBuilder().enableOneTimeProducts().build())
				.enableAutoServiceReconnection()
				.build();
		billing.startConnection(new BillingClientStateListener() {
			@Override
			public void onBillingSetupFinished(@NonNull BillingResult result) {
				if (result.getResponseCode() == BillingClient.BillingResponseCode.OK) {
					loadProducts();
					loadPurchases(-1);
				} else {
					billing.endConnection();
					billing = null;
					changed();
				}
			}

			@Override
			public void onBillingServiceDisconnected() {
				// Play Billing reconnects on its own (enableAutoServiceReconnection).
			}
		});
	}

	@Override
	public void onMainResume() {
		if (billing != null && billing.isReady()) {
			loadPurchases(-1);
		}
	}

	private void loadProducts() {
		final int request = catalogue;
		if (productIds.isEmpty()) {
			return;
		}
		List<QueryProductDetailsParams.Product> list = new ArrayList<>();
		for (String id : productIds) {
			list.add(QueryProductDetailsParams.Product.newBuilder().setProductId(id).setProductType(BillingClient.ProductType.INAPP).build());
		}
		billing.queryProductDetailsAsync(QueryProductDetailsParams.newBuilder().setProductList(list).build(), (result, details) -> {
			if (result.getResponseCode() != BillingClient.BillingResponseCode.OK) {
				return;
			}
			runOnHostThread(() -> {
				if (request != catalogue) {
					return;
				}
				for (ProductDetails product : details.getProductDetailsList()) {
					products.put(product.getProductId(), product);
					ProductDetails.OneTimePurchaseOfferDetails offer = product.getOneTimePurchaseOfferDetails();
					if (offer != null) {
						prices.put(product.getProductId(), offer.getFormattedPrice());
					}
				}
				changed();
			});
		});
	}

	// What the player owns now, from Play's cache (it works offline). A purchase still to be
	// acknowledged is acknowledged here: Google refunds one that isn't within three days.
	private void loadPurchases(int callId) {
		loadPurchases(callId, null);
	}

	private void loadPurchases(int callId, @Nullable String expectedProduct) {
		final long request = ++nextOwnershipRequest;
		final int requestedCatalogue = catalogue;
		billing.queryPurchasesAsync(QueryPurchasesParams.newBuilder().setProductType(BillingClient.ProductType.INAPP).build(), (result, purchases) -> {
			if (result.getResponseCode() != BillingClient.BillingResponseCode.OK) {
				if (callId >= 0) {
					runOnHostThread(() -> finish(callId, "failed", result.getDebugMessage()));
				}
				return;
			}
			runOnHostThread(() -> {
				if (requestedCatalogue != catalogue) {
					if (callId >= 0) {
						finish(callId, "superseded", "The product list changed during the request.");
					}
					return;
				}
				// A query started before a purchase can finish after its listener.
				if (request > appliedOwnershipRequest) {
					appliedOwnershipRequest = request;
					owned.clear();
					for (Purchase purchase : purchases) {
						keep(purchase);
					}
					changed();
				}
				if (expectedProduct != null && !owned.contains(expectedProduct)) {
					finish(callId, "failed", "Google Play did not confirm ownership.");
				} else if (callId >= 0) {
					finish(callId, null, null);
				}
			});
		});
	}

	private void keep(Purchase purchase) {
		if (purchase.getPurchaseState() != Purchase.PurchaseState.PURCHASED) {
			return;
		}
		if (!productIds.containsAll(purchase.getProducts())) {
			return;
		}
		owned.addAll(purchase.getProducts());
		if (!purchase.isAcknowledged()) {
			billing.acknowledgePurchase(AcknowledgePurchaseParams.newBuilder().setPurchaseToken(purchase.getPurchaseToken()).build(), result -> {});
		}
	}

	@UsedByGodot
	public void purchase(int callId, String productId) {
		runOnHostThread(() -> buy(callId, productId));
	}

	private void buy(int callId, String productId) {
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
		list.add(BillingFlowParams.ProductDetailsParams.newBuilder().setProductDetails(product).build());
		purchasing = productId;
		purchaseCallId = callId;
		BillingResult result = billing.launchBillingFlow(activity, BillingFlowParams.newBuilder().setProductDetailsParamsList(list).build());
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
			int callId = purchaseCallId;
			int code = result.getResponseCode();
			boolean pending = false;
			boolean matched = false;
			if (code == BillingClient.BillingResponseCode.OK && purchases != null) {
				for (Purchase purchase : purchases) {
					if (callId >= 0 && purchase.getProducts().contains(purchasing)) {
						matched = true;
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
				} else if (owned.contains(purchasing)) {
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
	public void restore(int callId) {
		runOnHostThread(() -> restorePurchases(callId));
	}

	private void restorePurchases(int callId) {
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
