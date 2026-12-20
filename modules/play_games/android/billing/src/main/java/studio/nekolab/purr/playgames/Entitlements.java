package studio.nekolab.purr.playgames;

import com.android.billingclient.api.Purchase;
import java.util.HashSet;
import java.util.Set;

final class Entitlements {
	static Set<String> active(Iterable<Purchase> transactions, Set<String> consumables) {
		Set<String> result = new HashSet<>();
		for (Purchase purchase : transactions) {
			if (purchase.getPurchaseState() == Purchase.PurchaseState.PURCHASED && !purchase.isSuspended()) {
				result.addAll(purchase.getProducts());
			}
		}
		result.removeAll(consumables);
		return result;
	}
}
