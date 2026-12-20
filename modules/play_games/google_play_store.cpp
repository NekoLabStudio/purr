#include "google_play_store.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "modules/purr/store_call.h"

Object *GooglePlayStore::android() const {
	return bool(GLOBAL_GET("google_play/billing")) && Engine::get_singleton()->has_singleton("PurrStoreAndroid") ? Engine::get_singleton()->get_singleton_object("PurrStoreAndroid") : nullptr;
}

// Godot registers Java plugins after the modules, so the plugin is looked up when first used.
bool GooglePlayStore::connect_android() {
	Object *plugin = android();
	if (!plugin) {
		return false;
	}
	if (!plugin->is_connected(SNAME("finished"), callable_mp(this, &GooglePlayStore::finished))) {
		plugin->connect(SNAME("finished"), callable_mp(this, &GooglePlayStore::finished));
		plugin->connect("state", callable_mp(this, &GooglePlayStore::state_changed));
	}
	return true;
}

bool GooglePlayStore::is_available() const {
	Object *plugin = android();
	return plugin && (bool)plugin->call(SNAME("isAvailable"));
}

void GooglePlayStore::state_changed(const Dictionary &p_state) {
	// Java can already have queued this snapshot when a game replaces its catalogue.
	if (int(p_state.get("catalogue", 0)) != catalogue) {
		return;
	}
	transactions = p_state.get("transactions", Dictionary());
	details = p_state.get("details", Dictionary());
	status = p_state.get("status", "unavailable");
	const Dictionary purchases = p_state.get("owned", Dictionary());
	const Dictionary amounts = p_state.get("prices", Dictionary());
	owned.clear();
	prices.clear();
	for (const String &id : products) {
		if (bool(purchases.get(id, false))) {
			owned.insert(id);
		}
		if (amounts.has(id)) {
			prices[id] = amounts[id];
		}
	}
	emit_signal(SNAME("changed"));
}

Dictionary GooglePlayStore::get_product_details(const String &p_product_id) const {
	return Dictionary(details.get(p_product_id, Dictionary())).duplicate(true);
}

String GooglePlayStore::get_entitlement_state(const String &p_product_id) const {
	if (!products.has(p_product_id)) {
		return "unavailable";
	}
	if (status != "ready") {
		return status;
	}
	if (owns(p_product_id)) {
		return "owned";
	}
	for (const KeyValue<Variant, Variant> &entry : transactions) {
		const Dictionary record = entry.value;
		if (bool(record.get("pending", false)) && Array(record.get("products", Array())).has(p_product_id)) {
			return "pending";
		}
	}
	return "unowned";
}

void GooglePlayStore::reset_catalogue(const PackedStringArray &p_ids) {
	catalogue = catalogue == INT32_MAX ? 1 : catalogue + 1;
	status = is_available() ? "loading" : "unavailable";
	transactions.clear();
	details.clear();
	prices.clear();
	owned.clear();
	products = p_ids;
}

void GooglePlayStore::load_catalogue(const PackedStringArray &p_items, const PackedStringArray &p_consumables, const PackedStringArray &p_subscriptions, bool p_server_acknowledges) {
	PackedStringArray ids = p_items;
	ids.append_array(p_consumables);
	ids.append_array(p_subscriptions);
	HashSet<String> seen;
	for (const String &id : ids) {
		ERR_FAIL_COND_MSG(id.is_empty() || seen.has(id), "Google Play product IDs must be nonempty and unique.");
		seen.insert(id);
	}
	// Keep the original product types, acknowledgement policy and tokens
	// until the purchase result has reached every waiting caller.
	if (purchases_in_flight > 0) {
		next_catalogue = callable_mp(this, &GooglePlayStore::load_catalogue).bind(p_items, p_consumables, p_subscriptions, p_server_acknowledges);
		return;
	}
	reset_catalogue(ids);
	if (connect_android()) {
		android()->call("catalogue", catalogue, p_items, p_consumables, p_subscriptions, p_server_acknowledges);
	}
}

void GooglePlayStore::load_products(const PackedStringArray &p_product_ids) {
	load_catalogue(p_product_ids, PackedStringArray(), PackedStringArray(), false);
}

String GooglePlayStore::get_price(const String &p_product_id) const {
	const HashMap<String, String>::ConstIterator price = prices.find(p_product_id);
	return price ? price->value : String();
}

int GooglePlayStore::add_call(const Callable &p_done) {
	const int id = next_call_id++;
	pending[id] = p_done;
	return id;
}

void GooglePlayStore::finished(int p_call_id, const Dictionary &p_result) {
	const HashMap<int, Callable>::Iterator call = pending.find(p_call_id);
	if (!call) {
		return;
	}
	const Callable done = call->value;
	pending.remove(call);
	done.call_deferred(p_result);
}

void GooglePlayStore::complete_purchase(const Dictionary &p_result, const Callable &p_done) {
	p_done.call(p_result);
	if (--purchases_in_flight == 0 && !next_catalogue.is_null()) {
		const Callable load = next_catalogue;
		next_catalogue = Callable();
		load.call();
	}
}

template <typename... Args>
Signal GooglePlayStore::transact(const StringName &p_method, const Args &...p_args) {
	Ref<StoreCall> call;
	call.instantiate();
	const Signal completed(call.ptr(), SNAME("completed"));
	const Callable done = callable_mp_static(&StoreCall::finish).bind(call);
	if (!connect_android()) {
		Dictionary result;
		result["ok"] = false;
		result["error"] = "unavailable";
		result["message"] = "Google Play's store isn't in this build.";
		done.call_deferred(result);
		return completed;
	}
	const bool purchase = p_method == SNAME("purchase") || p_method == SNAME("purchaseOffer");
	if (purchase) {
		purchases_in_flight++;
	}
	android()->call(p_method, add_call(purchase ? callable_mp(this, &GooglePlayStore::complete_purchase).bind(done) : done), p_args...);
	return completed;
}

Signal GooglePlayStore::purchase(const String &p_product_id) {
	return transact(SNAME("purchase"), p_product_id);
}

Signal GooglePlayStore::purchase_offer(const String &p_product_id, const String &p_offer_token, const String &p_old_token, int p_replacement_mode, const String &p_account_id) {
	return transact(SNAME("purchaseOffer"), p_product_id, p_offer_token, p_old_token, p_replacement_mode, p_account_id);
}

Signal GooglePlayStore::consume(const String &p_token) {
	return transact(SNAME("consume"), p_token);
}

Signal GooglePlayStore::restore() {
	return transact(SNAME("restore"));
}

Signal GooglePlayStore::manage_subscription(const String &p_product_id) {
	return transact(SNAME("manageSubscription"), p_product_id);
}

void GooglePlayStore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("manage_subscription", "product_id"), &GooglePlayStore::manage_subscription);
	ClassDB::bind_method(D_METHOD("load_catalogue", "items", "consumables", "subscriptions", "server_acknowledges"), &GooglePlayStore::load_catalogue);
	ClassDB::bind_method(D_METHOD("get_product_details", "product_id"), &GooglePlayStore::get_product_details);
	ClassDB::bind_method(D_METHOD("get_transactions"), &GooglePlayStore::get_transactions);
	ClassDB::bind_method(D_METHOD("are_entitlements_ready"), &GooglePlayStore::are_entitlements_ready);
	ClassDB::bind_method(D_METHOD("get_entitlement_state", "product_id"), &GooglePlayStore::get_entitlement_state);
	ClassDB::bind_method(D_METHOD("purchase_offer", "product_id", "offer_token", "old_token", "replacement_mode", "account_id"), &GooglePlayStore::purchase_offer);
	ClassDB::bind_method(D_METHOD("consume", "token"), &GooglePlayStore::consume);
	ClassDB::bind_method(D_METHOD("is_available"), &GooglePlayStore::is_available);
	ClassDB::bind_method(D_METHOD("load_products", "product_ids"), &GooglePlayStore::load_products);
	ClassDB::bind_method(D_METHOD("get_price", "product_id"), &GooglePlayStore::get_price);
	ClassDB::bind_method(D_METHOD("owns", "product_id"), &GooglePlayStore::owns);
	ClassDB::bind_method(D_METHOD("purchase", "product_id"), &GooglePlayStore::purchase);
	ClassDB::bind_method(D_METHOD("restore"), &GooglePlayStore::restore);
	ADD_SIGNAL(MethodInfo("changed"));
}
