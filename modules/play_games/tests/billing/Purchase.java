// Stand-in for the Billing client in the JVM-only entitlement tests.
package com.android.billingclient.api;

import java.util.List;

public record Purchase(int state, boolean suspended, List<String> products) {
	public static final class PurchaseState {
		public static final int PURCHASED = 1;
		public static final int PENDING = 2;
	}

	public int getPurchaseState() { return state; }
	public boolean isSuspended() { return suspended; }
	public List<String> getProducts() { return products; }
}
