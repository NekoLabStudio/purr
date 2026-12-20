#pragma once

#include "core/object/class_db.h"

class AppStore : public Object {
	GDCLASS(AppStore, Object);

	Dictionary owned;
	Dictionary products;

	uint64_t catalogue = 0;
	bool ready = false;
	void transaction_received(const Dictionary &p_result, uint64_t p_catalogue);
	void entitlements_loaded(const Dictionary &p_owned, const Dictionary &p_result, uint64_t p_catalogue);
	void prices_loaded(const Dictionary &p_prices, const Dictionary &p_result, uint64_t p_catalogue);

protected:
	static void _bind_methods();

public:
	~AppStore() override;
	bool are_entitlements_ready() const { return ready; }
	bool is_available() const;
	void load_products(const PackedStringArray &p_product_ids);
	bool owns(const String &p_product_id) const { return owned.has(p_product_id); }
	Dictionary get_product(const String &p_product_id) const;
	Dictionary get_entitlement(const String &p_product_id) const;
	Signal get_transaction_history();
	Signal get_unfinished_transactions();
	Signal finish_transaction(const String &p_transaction_id);
	Signal get_subscription_status(const String &p_product_id);
	Signal get_subscription_offers(const String &p_product_id);
	Signal get_app_transaction();
	Signal get_storefront();
	Signal show_manage_subscriptions();
	Signal show_offer_code_redemption();
	Signal request_review();
	Signal request_refund(const String &p_transaction_id);
	Signal purchase_with_offer(const String &p_product_id, const String &p_offer_id, const String &p_signature = String());
	String get_price(const String &p_product_id) const;
	Signal purchase(const String &p_product_id);
	Signal restore();
};
