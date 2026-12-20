#include "google_play.h"

#include "core/config/engine.h"
#include "core/io/json.h"
#include "core/object/callable_mp.h"

bool GooglePlay::is_available() const {
	return Engine::get_singleton()->has_singleton("AndroidDeviceInfo");
}

Signal GooglePlay::request(const StringName &p_plugin, const String &p_action, const String &p_value) {
	Ref<StoreCall> call;
	call.instantiate();
	Signal result(call.ptr(), SNAME("completed"));
	Engine *engine = Engine::get_singleton();
	if (!engine->has_singleton(p_plugin)) {
		Dictionary error;
		error["ok"] = false;
		error["error"] = "unavailable";
		error["message"] = "This Android integration is not in the export.";
		callable_mp_static(&StoreCall::finish).call_deferred(error, call);
		return result;
	}
	Object *plugin = engine->get_singleton_object(p_plugin);
	const Callable done = callable_mp(this, &GooglePlay::finished);
	if (!plugin->is_connected(SNAME("finished"), done)) {
		plugin->connect(SNAME("finished"), done, CONNECT_DEFERRED);
		plugin->connect(SNAME("progress"), callable_mp(this, &GooglePlay::progress), CONNECT_DEFERRED);
	}
	const int id = next_id++;
	pending[id] = call;
	plugin->call("request", id, p_action, p_value);
	return result;
}

void GooglePlay::finished(int p_id, const Dictionary &p_result) {
	if (pending.has(p_id)) {
		const Ref<StoreCall> call = pending[p_id];
		pending.erase(p_id);
		StoreCall::finish(p_result, call);
	}
}

void GooglePlay::progress(const Dictionary &p_result) {
	if (p_result.has("actions")) {
		emit_signal(SNAME("input_map_changed"), p_result);
		return;
	}
	emit_signal(p_result.has("pack") ? SNAME("pack_changed") : SNAME("update_changed"), p_result);
}

Signal GooglePlay::get_device_info() {
	return request("AndroidDeviceInfo", "info");
}

Signal GooglePlay::request_review() {
	return request("PlayReviewsAndroid", "review");
}

Signal GooglePlay::get_install_referrer() {
	return request("PlayReferrerAndroid", "read");
}

Signal GooglePlay::check_update() {
	return request("PlayUpdatesAndroid", "check");
}

Signal GooglePlay::start_update(bool p_immediate) {
	return request("PlayUpdatesAndroid", p_immediate ? "immediate" : "flexible");
}

Signal GooglePlay::complete_update() {
	return request("PlayUpdatesAndroid", "complete");
}

Signal GooglePlay::get_pack_state(const String &p_pack) {
	return request("PlayAssetsAndroid", "state", p_pack);
}

Signal GooglePlay::request_pack(const String &p_pack) {
	return request("PlayAssetsAndroid", "fetch", p_pack);
}

Signal GooglePlay::cancel_pack(const String &p_pack) {
	return request("PlayAssetsAndroid", "cancel", p_pack);
}

Signal GooglePlay::remove_pack(const String &p_pack) {
	return request("PlayAssetsAndroid", "remove", p_pack);
}

Signal GooglePlay::confirm_download() {
	return request("PlayAssetsAndroid", "confirm");
}

Signal GooglePlay::prepare_integrity(int64_t p_project_number) {
	return request("PlayIntegrityAndroid", "prepare", String::num_int64(p_project_number));
}

Signal GooglePlay::request_integrity_token(const String &p_request_hash) {
	return request("PlayIntegrityAndroid", "token", p_request_hash);
}

Signal GooglePlay::show_integrity_dialog(int64_t p_dialog_type) {
	return request("PlayIntegrityAndroid", "dialog", String::num_int64(p_dialog_type));
}

Signal GooglePlay::set_input_map(const Dictionary &p_mapping) {
	return request("PlayInputAndroid", "map", JSON::stringify(p_mapping));
}

void GooglePlay::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &GooglePlay::is_available);
	ClassDB::bind_method(D_METHOD("get_device_info"), &GooglePlay::get_device_info);
	ClassDB::bind_method(D_METHOD("request_review"), &GooglePlay::request_review);
	ClassDB::bind_method(D_METHOD("get_install_referrer"), &GooglePlay::get_install_referrer);
	ClassDB::bind_method(D_METHOD("check_update"), &GooglePlay::check_update);
	ClassDB::bind_method(D_METHOD("start_update", "immediate"), &GooglePlay::start_update);
	ClassDB::bind_method(D_METHOD("complete_update"), &GooglePlay::complete_update);
	ClassDB::bind_method(D_METHOD("get_pack_state", "pack"), &GooglePlay::get_pack_state);
	ClassDB::bind_method(D_METHOD("request_pack", "pack"), &GooglePlay::request_pack);
	ClassDB::bind_method(D_METHOD("cancel_pack", "pack"), &GooglePlay::cancel_pack);
	ClassDB::bind_method(D_METHOD("remove_pack", "pack"), &GooglePlay::remove_pack);
	ClassDB::bind_method(D_METHOD("confirm_download"), &GooglePlay::confirm_download);
	ClassDB::bind_method(D_METHOD("prepare_integrity", "project_number"), &GooglePlay::prepare_integrity);
	ClassDB::bind_method(D_METHOD("request_integrity_token", "request_hash"), &GooglePlay::request_integrity_token);
	ClassDB::bind_method(D_METHOD("show_integrity_dialog", "dialog_type"), &GooglePlay::show_integrity_dialog);
	ClassDB::bind_method(D_METHOD("set_input_map", "mapping"), &GooglePlay::set_input_map);
	ADD_SIGNAL(MethodInfo("input_map_changed", PropertyInfo(Variant::DICTIONARY, "mapping")));
	ADD_SIGNAL(MethodInfo("pack_changed", PropertyInfo(Variant::DICTIONARY, "state")));
	ADD_SIGNAL(MethodInfo("update_changed", PropertyInfo(Variant::DICTIONARY, "state")));
}
