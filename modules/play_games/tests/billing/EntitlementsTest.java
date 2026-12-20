package studio.nekolab.purr.playgames;

import com.android.billingclient.api.Purchase;
import java.util.List;
import java.util.Set;

public class EntitlementsTest {
	public static void main(String[] args) {
		var active = new Purchase(Purchase.PurchaseState.PURCHASED, false, List.of("plan"));
		var paused = new Purchase(Purchase.PurchaseState.PURCHASED, true, List.of("plan"));
		var pending = new Purchase(Purchase.PurchaseState.PENDING, false, List.of("pending"));
		var items = new Purchase(Purchase.PurchaseState.PURCHASED, false, List.of("expansion", "coins"));
		var consumables = Set.of("coins");
		assert Entitlements.active(List.of(active, paused, pending, items), consumables).equals(Set.of("plan", "expansion"));
		assert Entitlements.active(List.of(paused, pending, items), consumables).equals(Set.of("expansion"));
		assert Entitlements.active(List.of(paused, active, active), consumables).equals(Set.of("plan"));
		assert Entitlements.active(List.of(), consumables).isEmpty();
		System.out.println("PASS billing entitlements");
	}
}
