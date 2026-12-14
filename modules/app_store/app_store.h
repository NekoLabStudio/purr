#pragma once

#include "core/object/class_db.h"

#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"

class AppStore : public Object {
	GDCLASS(AppStore, Object);

	HashSet<String> owned;
	HashMap<String, String> prices;

	uint64_t catalogue = 0;
	void loaded(const PackedStringArray &p_owned, const Dictionary &p_prices, uint64_t p_catalogue);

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
