#pragma once

#include "core/object/class_db.h"

#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"

class GooglePlayStore : public Object {
	GDCLASS(GooglePlayStore, Object);

	PackedStringArray products;
	HashSet<String> owned;
	HashMap<String, String> prices;
	int next_call_id = 1;
	HashMap<int, Callable> pending; // Calls to the plugin waiting for its answer.

	Object *android() const;
	bool connect_android();
	int add_call(const Callable &p_done);
	void finished(int p_call_id, const Dictionary &p_result);
	void plugin_changed(const Dictionary &p_owned, const Dictionary &p_prices);

protected:
	static void _bind_methods();

public:
	bool is_available() const;
	void load_products(const PackedStringArray &p_product_ids);
	bool owns(const String &p_product_id) const { return owned.has(p_product_id); }
	String get_price(const String &p_product_id) const;
	Signal purchase(const String &p_product_id);
	Signal restore();
};
