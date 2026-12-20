#import <Foundation/Foundation.h>

#include "app_store.h"

#import "purr_app_store-Swift.gen.h"

#include "core/io/json.h"
#include "core/object/callable_mp.h"
#include "modules/purr/store_call.h"

namespace {

String ns_string(NSString *p_string) {
	return p_string ? String::utf8(p_string.UTF8String) : String();
}

using StoreEntries = NSArray<NSDictionary<NSString *, NSString *> *>;

Dictionary entry_of(NSDictionary<NSString *, NSString *> *p_entry) {
	Dictionary entry;
	for (NSString *key in p_entry) {
		const String field = ns_string(key);
		const String value = ns_string(p_entry[key]);
		if (field.ends_with("_at") || field == "quantity" || field == "period" || field == "period_count") {
			entry[field] = value.to_int();
		} else if (field == "eligible" || field == "will_auto_renew") {
			entry[field] = value == "true";
		} else if (field == "eligible_win_back_offers") {
			entry[field] = JSON::parse_string(value);
		} else {
			entry[field] = value;
		}
	}
	return entry;
}

Dictionary indexed(StoreEntries *p_entries) {
	Dictionary entries;
	for (NSDictionary<NSString *, NSString *> *item in p_entries) {
		entries[ns_string(item[@"product_id"])] = entry_of(item);
	}
	return entries;
}

Dictionary result_of(NSString *p_error, NSString *p_message) {
	Dictionary result;
	result["ok"] = p_error.length == 0;
	if (p_error.length > 0) {
		result["error"] = ns_string(p_error);
		result["message"] = ns_string(p_message);
	}
	return result;
}

NSString *native(const String &p_value) {
	return [NSString stringWithUTF8String:p_value.utf8().get_data()];
}

using Completion = void (^)(NSString *, NSString *);
using ItemCompletion = void (^)(NSDictionary<NSString *, NSString *> *, NSString *, NSString *);
using ListCompletion = void (^)(StoreEntries *, NSString *, NSString *);

struct Request {
	Ref<StoreCall> call;
	Callable done;

	Request() {
		call.instantiate();
		done = callable_mp_static(&StoreCall::finish).bind(call);
	}

	Signal signal() const { return Signal(call.ptr(), SNAME("completed")); }

	Completion completion() const {
		const Callable callback = done;
		return ^(NSString *error, NSString *message) {
			callback.call_deferred(result_of(error, message));
		};
	}

	ItemCompletion item(const String &p_key) const {
		const Callable callback = done;
		const String key = p_key;
		return ^(NSDictionary<NSString *, NSString *> *item, NSString *error, NSString *message) {
			Dictionary result = result_of(error, message);
			result[key] = entry_of(item);
			callback.call_deferred(result);
		};
	}

	ListCompletion list(const String &p_key) const {
		const Callable callback = done;
		const String key = p_key;
		return ^(StoreEntries *entries, NSString *error, NSString *message) {
			Dictionary result = result_of(error, message);
			Array values;
			for (NSDictionary<NSString *, NSString *> *entry in entries) {
				values.push_back(entry_of(entry));
			}
			result[key] = values;
			callback.call_deferred(result);
		};
	}
};

} // namespace

AppStore::~AppStore() {
	[PurrStoreKit stop];
}

bool AppStore::is_available() const {
	return [PurrStoreKit isAvailable];
}

void AppStore::load_products(const PackedStringArray &p_product_ids) {
	ready = false;
	owned = Dictionary();
	products = Dictionary();
	NSMutableArray<NSString *> *ids = [NSMutableArray array];
	for (const String &id : p_product_ids) {
		[ids addObject:[NSString stringWithUTF8String:id.utf8().get_data()]];
	}
	const Callable entitlements = callable_mp(this, &AppStore::entitlements_loaded).bind(++catalogue);
	const Callable transaction = callable_mp(this, &AppStore::transaction_received).bind(catalogue);
	const Callable catalogue_loaded = callable_mp(this, &AppStore::prices_loaded).bind(catalogue);
	[PurrStoreKit start:ids
				entitlements:^(StoreEntries *entries, NSString *error, NSString *message) {
					entitlements.call_deferred(indexed(entries), result_of(error, message));
				}
				transaction:^(NSDictionary<NSString *, NSString *> *entry, NSString *error, NSString *message) {
					Dictionary result = result_of(error, message);
					result["transaction"] = entry_of(entry);
					transaction.call_deferred(result);
				}
				productsLoaded:^(StoreEntries *entries, NSString *error, NSString *message) {
					catalogue_loaded.call_deferred(indexed(entries), result_of(error, message));
				}];
}

void AppStore::transaction_received(const Dictionary &p_result, uint64_t p_catalogue) {
	if (p_catalogue == catalogue) {
		emit_signal(SNAME("transaction_updated"), p_result);
	}
}

void AppStore::entitlements_loaded(const Dictionary &p_owned, const Dictionary &p_result, uint64_t p_catalogue) {
	if (p_catalogue != catalogue) {
		return;
	}
	ready = p_result["ok"];
	owned = p_owned;
	emit_signal(SNAME("entitlements_updated"), p_result);
	if (p_catalogue == catalogue) {
		emit_signal(SNAME("changed"));
	}
}

void AppStore::prices_loaded(const Dictionary &p_prices, const Dictionary &p_result, uint64_t p_catalogue) {
	if (p_catalogue != catalogue) {
		return;
	}
	products = p_prices;
	emit_signal(SNAME("prices_updated"), p_result);
	if (p_catalogue == catalogue) {
		emit_signal(SNAME("changed"));
	}
}

String AppStore::get_price(const String &p_product_id) const {
	const Dictionary product = products.get(p_product_id, Dictionary());
	return product.get("display_price", "");
}

Dictionary AppStore::get_product(const String &p_product_id) const {
	return Dictionary(products.get(p_product_id, Dictionary())).duplicate();
}

Dictionary AppStore::get_entitlement(const String &p_product_id) const {
	return Dictionary(owned.get(p_product_id, Dictionary())).duplicate();
}

Signal AppStore::get_transaction_history() {
	Request request;
	[PurrStoreKit history:NO done:request.list("transactions")];
	return request.signal();
}

Signal AppStore::get_unfinished_transactions() {
	Request request;
	[PurrStoreKit history:YES done:request.list("transactions")];
	return request.signal();
}

Signal AppStore::finish_transaction(const String &p_transaction_id) {
	Request request;
	[PurrStoreKit finishTransaction:native(p_transaction_id) done:request.completion()];
	return request.signal();
}

Signal AppStore::get_subscription_status(const String &p_product_id) {
	Request request;
	[PurrStoreKit subscription:native(p_product_id) offers:NO done:request.list("statuses")];
	return request.signal();
}

Signal AppStore::get_subscription_offers(const String &p_product_id) {
	Request request;
	[PurrStoreKit subscription:native(p_product_id) offers:YES done:request.list("offers")];
	return request.signal();
}

Signal AppStore::get_app_transaction() {
	Request request;
	[PurrStoreKit appTransaction:request.item("transaction")];
	return request.signal();
}

Signal AppStore::get_storefront() {
	Request request;
	[PurrStoreKit storefront:request.item("storefront")];
	return request.signal();
}

Signal AppStore::show_manage_subscriptions() {
	Request request;
	[PurrStoreKit show:@"manage" transactionID:@"" done:request.completion()];
	return request.signal();
}

Signal AppStore::show_offer_code_redemption() {
	Request request;
	[PurrStoreKit show:@"redeem" transactionID:@"" done:request.completion()];
	return request.signal();
}

Signal AppStore::request_review() {
	Request request;
	[PurrStoreKit show:@"review" transactionID:@"" done:request.completion()];
	return request.signal();
}

Signal AppStore::request_refund(const String &p_transaction_id) {
	Request request;
	[PurrStoreKit show:@"refund" transactionID:native(p_transaction_id) done:request.completion()];
	return request.signal();
}

Signal AppStore::purchase(const String &p_product_id) {
	return purchase_with_offer(p_product_id, String());
}

Signal AppStore::purchase_with_offer(const String &p_product_id, const String &p_offer_id, const String &p_signature) {
	Request request;
	[PurrStoreKit purchase:native(p_product_id) offer:native(p_offer_id) signature:native(p_signature) done:request.item("transaction")];
	return request.signal();
}

Signal AppStore::restore() {
	Request request;
	[PurrStoreKit restore:request.completion()];
	return request.signal();
}

void AppStore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &AppStore::is_available);
	ClassDB::bind_method(D_METHOD("load_products", "product_ids"), &AppStore::load_products);
	ClassDB::bind_method(D_METHOD("get_product", "product_id"), &AppStore::get_product);
	ClassDB::bind_method(D_METHOD("get_entitlement", "product_id"), &AppStore::get_entitlement);
	ClassDB::bind_method(D_METHOD("get_transaction_history"), &AppStore::get_transaction_history);
	ClassDB::bind_method(D_METHOD("get_price", "product_id"), &AppStore::get_price);
	ClassDB::bind_method(D_METHOD("owns", "product_id"), &AppStore::owns);
	ClassDB::bind_method(D_METHOD("purchase", "product_id"), &AppStore::purchase);
	ClassDB::bind_method(D_METHOD("restore"), &AppStore::restore);
	ClassDB::bind_method(D_METHOD("are_entitlements_ready"), &AppStore::are_entitlements_ready);
	ClassDB::bind_method(D_METHOD("get_unfinished_transactions"), &AppStore::get_unfinished_transactions);
	ClassDB::bind_method(D_METHOD("finish_transaction", "transaction_id"), &AppStore::finish_transaction);
	ClassDB::bind_method(D_METHOD("get_subscription_status", "product_id"), &AppStore::get_subscription_status);
	ClassDB::bind_method(D_METHOD("get_subscription_offers", "product_id"), &AppStore::get_subscription_offers);
	ClassDB::bind_method(D_METHOD("get_app_transaction"), &AppStore::get_app_transaction);
	ClassDB::bind_method(D_METHOD("get_storefront"), &AppStore::get_storefront);
	ClassDB::bind_method(D_METHOD("show_manage_subscriptions"), &AppStore::show_manage_subscriptions);
	ClassDB::bind_method(D_METHOD("show_offer_code_redemption"), &AppStore::show_offer_code_redemption);
	ClassDB::bind_method(D_METHOD("request_review"), &AppStore::request_review);
	ClassDB::bind_method(D_METHOD("request_refund", "transaction_id"), &AppStore::request_refund);
	ClassDB::bind_method(D_METHOD("purchase_with_offer", "product_id", "offer_id", "signature"), &AppStore::purchase_with_offer, DEFVAL(String()));
	ADD_SIGNAL(MethodInfo("transaction_updated", PropertyInfo(Variant::DICTIONARY, "result")));
	ADD_SIGNAL(MethodInfo("entitlements_updated", PropertyInfo(Variant::DICTIONARY, "result")));
	ADD_SIGNAL(MethodInfo("prices_updated", PropertyInfo(Variant::DICTIONARY, "result")));
	ADD_SIGNAL(MethodInfo("changed"));
}
