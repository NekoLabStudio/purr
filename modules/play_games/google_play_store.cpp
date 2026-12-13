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
		plugin->connect(SNAME("changed"), callable_mp(this, &GooglePlayStore::plugin_changed));
	}
	return true;
}

bool GooglePlayStore::is_available() const {
	Object *plugin = android();
	return plugin && (bool)plugin->call(SNAME("isAvailable"));
}

void GooglePlayStore::load_products(const PackedStringArray &p_product_ids) {
	prices.clear();
	owned.clear();
	products = p_product_ids;
	if (connect_android()) {
		android()->call(SNAME("start"), p_product_ids);
	}
}

void GooglePlayStore::plugin_changed(const Dictionary &p_owned, const Dictionary &p_prices) {
	owned.clear();
	for (const KeyValue<Variant, Variant> &entry : p_owned) {
		if (products.has(entry.key) && bool(entry.value)) {
			owned.insert(entry.key);
		}
	}
	prices.clear();
	for (const KeyValue<Variant, Variant> &entry : p_prices) {
		if (products.has(entry.key)) {
			prices[entry.key] = entry.value;
		}
	}
	emit_signal(SNAME("changed"));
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

Signal GooglePlayStore::purchase(const String &p_product_id) {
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
	android()->call(SNAME("purchase"), add_call(done), p_product_id);
	return completed;
}

Signal GooglePlayStore::restore() {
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
	android()->call(SNAME("restore"), add_call(done));
	return completed;
}

void GooglePlayStore::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &GooglePlayStore::is_available);
	ClassDB::bind_method(D_METHOD("load_products", "product_ids"), &GooglePlayStore::load_products);
	ClassDB::bind_method(D_METHOD("get_price", "product_id"), &GooglePlayStore::get_price);
	ClassDB::bind_method(D_METHOD("owns", "product_id"), &GooglePlayStore::owns);
	ClassDB::bind_method(D_METHOD("purchase", "product_id"), &GooglePlayStore::purchase);
	ClassDB::bind_method(D_METHOD("restore"), &GooglePlayStore::restore);
	ADD_SIGNAL(MethodInfo("changed"));
}
