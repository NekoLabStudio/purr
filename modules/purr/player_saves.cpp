#include "player_saves.h"

#include "purr.h"

bool PlayerSaves::is_valid_slot(const String &p_slot) {
	if (p_slot.is_empty() || p_slot.length() > 64) {
		return false;
	}
	for (int i = 0; i < p_slot.length(); i++) {
		const char32_t c = p_slot[i];
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) {
			return false;
		}
	}
	return true;
}

bool PlayerSaves::current() const {
	Purr *purr = Purr::get_singleton();
	purr->ensure();
	return generation == purr->session();
}

PlayerSaves::Backend PlayerSaves::get_backend() const {
	return current() ? Purr::get_singleton()->backend() : BACKEND_LOCAL;
}

bool PlayerSaves::remove(const String &p_slot) {
	if (!has(p_slot) || p_slot == "purr_controls" || p_slot == "purr_options") {
		return false;
	}
	Dictionary summary;
	summary["purr_deleted"] = true;
	return Purr::get_singleton()->save(prefix + p_slot, Variant(), summary, true);
}

Dictionary PlayerSaves::get_slot_info(const String &p_slot) const {
	if (!current() || !is_valid_slot(p_slot)) {
		return Dictionary();
	}
	return Purr::get_singleton()->slot_info(prefix + p_slot);
}

bool PlayerSaves::save(const String &p_slot, const Variant &p_data, const Dictionary &p_summary) {
	ERR_FAIL_COND_V(!current() || !is_valid_slot(p_slot), false);
	ERR_FAIL_COND_V_MSG(p_slot == "purr_controls" || p_slot == "purr_options", false, "This slot is reserved for player preferences.");
	return Purr::get_singleton()->save(prefix + p_slot, p_data, p_summary);
}

Variant PlayerSaves::load(const String &p_slot) const {
	ERR_FAIL_COND_V(!current() || !is_valid_slot(p_slot), Variant());
	return Purr::get_singleton()->read(prefix + p_slot).get("data", Variant());
}

bool PlayerSaves::has(const String &p_slot) const {
	if (!current() || !is_valid_slot(p_slot)) {
		return false;
	}
	const Dictionary record = Purr::get_singleton()->read(prefix + p_slot);
	return !record.is_empty() && !bool(record.get("deleted", false));
}

Dictionary PlayerSaves::get_summary(const String &p_slot) const {
	ERR_FAIL_COND_V(!current() || !is_valid_slot(p_slot), Dictionary());
	return Purr::get_singleton()->read(prefix + p_slot).get("summary", Dictionary());
}

PackedStringArray PlayerSaves::get_slots() const {
	PackedStringArray slots;
	ERR_FAIL_COND_V(!current(), slots);
	for (const String &key : Purr::get_singleton()->keys()) {
		if (key.begins_with(prefix)) {
			const String slot = key.trim_prefix(prefix);
			if (slot != "purr_options" && slot != "purr_controls" && !bool(Purr::get_singleton()->read(key).get("deleted", false))) {
				slots.push_back(slot);
			}
		}
	}
	return slots;
}

void PlayerSaves::sync() {
	ERR_FAIL_COND(!current());
	Purr::get_singleton()->sync();
}

void PlayerSaves::resolve_conflict(const String &p_slot, bool p_keep_local) {
	ERR_FAIL_COND(!current() || !is_valid_slot(p_slot));
	Purr::get_singleton()->resolve(prefix + p_slot, p_keep_local);
}

Dictionary PlayerSaves::get_device_import(const String &p_id, const String &p_source) const {
	if (!current() || prefix != "m-") {
		Dictionary result;
		result["ok"] = false;
		result["error"] = "invalid_player";
		return result;
	}
	return Purr::get_singleton()->device_import(p_id, p_source, false, String(), false);
}

bool PlayerSaves::record_device_import(const String &p_id, const String &p_source, const String &p_revision, bool p_claim) {
	return current() && prefix == "m-" && bool(Purr::get_singleton()->device_import(p_id, p_source, true, p_revision, p_claim)["ok"]);
}

void PlayerSaves::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_device_import", "id", "source"), &PlayerSaves::get_device_import);
	ClassDB::bind_method(D_METHOD("record_device_import", "id", "source", "revision", "claim"), &PlayerSaves::record_device_import);
	ClassDB::bind_method(D_METHOD("remove", "slot"), &PlayerSaves::remove);
	ClassDB::bind_method(D_METHOD("get_slot_info", "slot"), &PlayerSaves::get_slot_info);
	ClassDB::bind_method(D_METHOD("get_backend"), &PlayerSaves::get_backend);
	ClassDB::bind_method(D_METHOD("save", "slot", "data", "summary"), &PlayerSaves::save, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_slots"), &PlayerSaves::get_slots);
	ClassDB::bind_method(D_METHOD("load", "slot"), &PlayerSaves::load);
	ClassDB::bind_method(D_METHOD("has", "slot"), &PlayerSaves::has);
	ClassDB::bind_method(D_METHOD("get_summary", "slot"), &PlayerSaves::get_summary);
	ClassDB::bind_method(D_METHOD("sync"), &PlayerSaves::sync);
	ClassDB::bind_method(D_METHOD("resolve_conflict", "slot", "keep_local"), &PlayerSaves::resolve_conflict);

	ADD_SIGNAL(MethodInfo("synced", PropertyInfo(Variant::STRING, "slot")));
	ADD_SIGNAL(MethodInfo("conflict", PropertyInfo(Variant::STRING, "slot"), PropertyInfo(Variant::DICTIONARY, "local_summary"), PropertyInfo(Variant::DICTIONARY, "remote_summary")));

	BIND_ENUM_CONSTANT(BACKEND_LOCAL);
	BIND_ENUM_CONSTANT(BACKEND_STEAM);
	BIND_ENUM_CONSTANT(BACKEND_ICLOUD);
	BIND_ENUM_CONSTANT(BACKEND_PLAY_GAMES);
	BIND_ENUM_CONSTANT(BACKEND_PLAYFAB);
}
