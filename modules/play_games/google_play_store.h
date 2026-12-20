#pragma once

#include "core/object/class_db.h"

#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"

class GooglePlayStore : public Object {
	GDCLASS(GooglePlayStore, Object);

	int catalogue = 0;
	PackedStringArray products;
	HashSet<String> owned;
	Dictionary transactions;
	Dictionary details;
	String status = "unavailable";
	void state_changed(const Dictionary &p_state);
	void reset_catalogue(const PackedStringArray &p_ids);
	HashMap<String, String> prices;
	int next_call_id = 1;
	HashMap<int, Callable> pending; // Calls to the plugin waiting for its answer.
	int purchases_in_flight = 0;
	Callable next_catalogue;

	Object *android() const;
	bool connect_android();
	template <typename... Args>
	Signal transact(const StringName &p_method, const Args &...p_args);
	int add_call(const Callable &p_done);
	void finished(int p_call_id, const Dictionary &p_result);
	void complete_purchase(const Dictionary &p_result, const Callable &p_done);

protected:
	static void _bind_methods();

public:
	bool is_available() const;
	void load_products(const PackedStringArray &p_product_ids);
	bool owns(const String &p_product_id) const { return owned.has(p_product_id); }
	String get_price(const String &p_product_id) const;
	Signal purchase(const String &p_product_id);
	Signal restore();
	Signal manage_subscription(const String &p_product_id);
	void load_catalogue(const PackedStringArray &p_items, const PackedStringArray &p_consumables, const PackedStringArray &p_subscriptions, bool p_server_acknowledges);
	bool are_entitlements_ready() const { return status == "ready"; }
	Dictionary get_transactions() const { return transactions.duplicate(true); }
	Dictionary get_product_details(const String &p_product_id) const;
	String get_entitlement_state(const String &p_product_id) const;
	Signal consume(const String &p_token);
	Signal purchase_offer(const String &p_product_id, const String &p_offer_token, const String &p_old_token, int p_replacement_mode, const String &p_account_id);
};
