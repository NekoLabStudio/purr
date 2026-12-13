#import <Foundation/Foundation.h>

#include "app_store.h"

#import "purr_app_store-Swift.gen.h"

#include "core/object/callable_mp.h"
#include "modules/purr/store_call.h"

namespace {

String ns_string(NSString *p_string) {
	return p_string ? String::utf8(p_string.UTF8String) : String();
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

} // namespace

bool AppStore::is_available() const {
	return [PurrStoreKit isAvailable];
}

void AppStore::load_products(const PackedStringArray &p_product_ids) {
	owned.clear();
	prices.clear();
	NSMutableArray<NSString *> *ids = [NSMutableArray array];
	for (const String &id : p_product_ids) {
		[ids addObject:[NSString stringWithUTF8String:id.utf8().get_data()]];
	}
	const Callable loaded_products = callable_mp(this, &AppStore::loaded).bind(++catalogue);
	[PurrStoreKit start:ids
				changed:^(NSArray<NSString *> *p_owned, NSDictionary<NSString *, NSString *> *p_prices) {
					PackedStringArray now_owned;
					for (NSString *id in p_owned) {
						now_owned.push_back(ns_string(id));
					}
					Dictionary now_prices;
					for (NSString *id in p_prices) {
						now_prices[ns_string(id)] = ns_string(p_prices[id]);
					}
					loaded_products.call_deferred(now_owned, now_prices);
				}];
}

void AppStore::loaded(const PackedStringArray &p_owned, const Dictionary &p_prices, uint64_t p_catalogue) {
	if (p_catalogue != catalogue) {
		return;
	}
	prices.clear();
	owned.clear();
	for (const String &id : p_owned) {
		owned.insert(id);
	}
	for (const KeyValue<Variant, Variant> &entry : p_prices) {
		prices[entry.key] = entry.value;
	}
	emit_signal(SNAME("changed"));
}

String AppStore::get_price(const String &p_product_id) const {
	const HashMap<String, String>::ConstIterator price = prices.find(p_product_id);
	return price ? price->value : String();
}

Signal AppStore::purchase(const String &p_product_id) {
	Ref<StoreCall> call;
	call.instantiate();
	const Signal completed(call.ptr(), SNAME("completed"));
	const Callable done = callable_mp_static(&StoreCall::finish).bind(call);
	[PurrStoreKit purchase:[NSString stringWithUTF8String:p_product_id.utf8().get_data()]
					  done:^(NSString *p_error, NSString *p_message) {
						  done.call_deferred(result_of(p_error, p_message));
					  }];
	return completed;
}

Signal AppStore::restore() {
	Ref<StoreCall> call;
	call.instantiate();
	const Signal completed(call.ptr(), SNAME("completed"));
	const Callable done = callable_mp_static(&StoreCall::finish).bind(call);
	[PurrStoreKit restore:^(NSString *p_error, NSString *p_message) {
		done.call_deferred(result_of(p_error, p_message));
	}];
	return completed;
}

void AppStore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &AppStore::is_available);
	ClassDB::bind_method(D_METHOD("load_products", "product_ids"), &AppStore::load_products);
	ClassDB::bind_method(D_METHOD("get_price", "product_id"), &AppStore::get_price);
	ClassDB::bind_method(D_METHOD("owns", "product_id"), &AppStore::owns);
	ClassDB::bind_method(D_METHOD("purchase", "product_id"), &AppStore::purchase);
	ClassDB::bind_method(D_METHOD("restore"), &AppStore::restore);
	ADD_SIGNAL(MethodInfo("changed"));
}
