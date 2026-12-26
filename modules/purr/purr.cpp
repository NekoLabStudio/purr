#include "purr.h"

#include "app_watcher.h"
#include "local_players.h"
#include "playfab.h"
#include "saves.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/core_bind.h"
#include "core/io/dir_access.h"
#include "core/io/marshalls.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"

#include "modules/controls/input_bindings.h"
#include "modules/options/options.h"

Purr *Purr::singleton = nullptr;

namespace {
Object *service(const StringName &p_name) {
	Engine *engine = Engine::get_singleton();
	return engine->has_singleton(p_name) ? engine->get_singleton_object(p_name) : nullptr;
}

String new_id() {
	uint8_t bytes[12];
	ERR_FAIL_COND_V(OS::get_singleton()->get_entropy(bytes, sizeof(bytes)) != OK, String());
	return String::hex_encode_buffer(bytes, sizeof(bytes));
}

// Longest remote name is 95 characters, within Play Games' limit of 100.
bool valid_key(const String &p_key) {
	if (p_key.begins_with("m-")) {
		return PlayerSaves::is_valid_slot(p_key.substr(2));
	}
	if (p_key.length() < 25 || !p_key.substr(1, 24).is_valid_hex_number(false)) {
		return false;
	}
	return (p_key[0] == 'r' && p_key.length() == 25) ||
			(p_key[0] == 'g' && p_key.length() > 26 && p_key[25] == '-' && PlayerSaves::is_valid_slot(p_key.substr(26)));
}

PackedByteArray pack(const Dictionary &p_value) {
	PackedByteArray bytes;
	int length = 0;
	ERR_FAIL_COND_V(encode_variant(p_value, nullptr, length, false) != OK, bytes);
	bytes.resize(length);
	ERR_FAIL_COND_V(encode_variant(p_value, bytes.ptrw(), length, false) != OK, PackedByteArray());
	return bytes;
}

Dictionary unpack(const PackedByteArray &p_bytes) {
	Variant value;
	if (p_bytes.is_empty() || decode_variant(value, p_bytes.ptr(), p_bytes.size(), nullptr, false) != OK || value.get_type() != Variant::DICTIONARY) {
		return Dictionary();
	}
	Dictionary record = value;
	const Variant revision = record.get("revision", Variant());
	if (record.get("deleted", false).get_type() != Variant::BOOL || (bool(record.get("deleted", false)) && record.get("data", Variant()).get_type() != Variant::NIL)) {
		return Dictionary();
	}
	if (!record.has("data") || revision.get_type() != Variant::STRING || String(revision).is_empty() ||
			record.get("base", "").get_type() != Variant::STRING || record.get("summary", Variant()).get_type() != Variant::DICTIONARY) {
		return Dictionary();
	}
	return record;
}

bool valid_download(const String &p_key, const Dictionary &p_record, const String &p_expected) {
	if (p_record.is_empty() || p_record["revision"] != p_expected) {
		return false;
	}
	if (p_key.begins_with("r")) {
		if (p_record["data"].get_type() != Variant::DICTIONARY) {
			return false;
		}
		const Dictionary profile = p_record["data"];
		const Variant name = profile.get("name", Variant());
		return name.get_type() == Variant::STRING && !String(name).strip_edges().is_empty() &&
				profile.get("archived", Variant()).get_type() == Variant::BOOL;
	}
	if (p_key == "m-purr_options" || p_key == "m-purr_controls" || (p_key.begins_with("g") && p_key.substr(26) == "purr_controls")) {
		return p_record["data"].get_type() == Variant::DICTIONARY;
	}
	return true;
}

bool dirty(const Dictionary &p_record) {
	return p_record.get("revision", "") != p_record.get("base", "");
}
} // namespace

Purr::Purr() {
	singleton = this;
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::STRING, "saves/backend", PROPERTY_HINT_ENUM, "automatic,steam,icloud,play_games,local,playfab"), "automatic");
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::STRING, "play_games/app_id", PROPERTY_HINT_PLACEHOLDER_TEXT, "123456789012"), "");
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "play_games/server_client_id"), "");
	GLOBAL_DEF(PropertyInfo(Variant::BOOL, "play_games/saved_games"), false);
	GLOBAL_DEF(PropertyInfo(Variant::INT, "play_games/conflict_policy", PROPERTY_HINT_ENUM, "Manual:-1,Longest Play Time:1,Last Known Good:2,Most Recent:3,Highest Progress:4"), 3);
	for (const char *feature : { "billing", "assets", "reviews", "updates", "referrer", "integrity", "pc_input" }) {
		GLOBAL_DEF(PropertyInfo(Variant::BOOL, String("google_play/") + feature), false);
	}
	GLOBAL_DEF(PropertyInfo(Variant::BOOL, "android/device_info"), false);
	GLOBAL_DEF(PropertyInfo(Variant::BOOL, "saves/sync_controls"), true);
	GLOBAL_DEF(PropertyInfo(Variant::PACKED_STRING_ARRAY, "saves/synced_options"), PackedStringArray());
	if (!Engine::get_singleton()->is_editor_hint()) {
		callable_mp(this, &Purr::ensure).call_deferred();
	}
}

Purr::~Purr() {
	singleton = nullptr;
}

// Keep only the cache key during a service outage. The authenticated ID is
// still required by platform() before any remote read or write.
void Purr::play_games_identity(const String &p_player, bool p_offline) {
	if (p_offline) {
		if (!p_player.is_empty()) {
			offline_play_account = "play_" + p_player.sha256_text();
		}
		return;
	}
	const bool recovering = !offline_play_account.is_empty();
	offline_play_account = String();
	// Switch profiles and notify the game before authentication_changed or
	// an awaiting caller can autosave the previous player's in-memory state.
	if (provider == "PlayGames" || bool(GLOBAL_GET("play_games/saved_games"))) {
		ensure();
	}
	if (recovering && provider == "PlayGames" && !p_player.is_empty()) {
		retry = SaveRetry();
		schedule();
	}
}

String Purr::identify(String &r_provider) {
	const String setting = GLOBAL_GET("saves/backend");
	r_provider = "";
	if (setting == "playfab") {
		PlayFab *playfab = PlayFab::get_singleton();
		if (playfab->get_player_id().is_empty()) {
			return "playfab_signed_out";
		}
		r_provider = "PlayFab";
		return playfab->account_key();
	}
	if (setting == "automatic" || setting == "steam") {
		Object *steam = service("Steam");
		if (steam) {
			Dictionary init = steam->call("get_steam_init_result");
			if (setting == "steam" && init.is_empty() && !Engine::get_singleton()->is_editor_hint()) {
				init = steam->call("steamInitEx", 0, true);
			}
			if ((int64_t)init.get("status", -1) == ClassDB::get_integer_constant("Steam", "STEAM_API_INIT_RESULT_OK")) {
				r_provider = "Steam";
				return "steam_" + String(steam->call("getSteamID"));
			}
		}
	}
	if (setting == "automatic" || setting == "icloud") {
		Object *icloud = service("ICloud");
		if (icloud && !String(icloud->call("get_container")).is_empty() && (setting == "icloud" || !OS::get_singleton()->has_feature("editor") || bool(icloud->call("is_available")))) {
			const Callable changed = callable_mp(this, &Purr::sync);
			if (!icloud->is_connected(SNAME("account_changed"), changed)) {
				icloud->connect(SNAME("account_changed"), changed);
			}
			r_provider = "ICloud";
			return "icloud_" + String(icloud->call("get_container")).sha256_text() + "_" + String(icloud->call("get_account_key"));
		}
	}
	if ((setting == "automatic" || setting == "play_games") && bool(GLOBAL_GET("play_games/saved_games"))) {
		Object *play = service("PlayGames");
		if (play && (!offline_play_account.is_empty() || bool(play->call("is_available")) || bool(play->call("is_authenticated")))) {
			r_provider = "PlayGames";
			return offline_play_account.is_empty() ? "play_" + String(play->call("get_player_id")).sha256_text() : offline_play_account;
		}
	}
	return "local";
}

Object *Purr::platform() const {
	if (provider.is_empty()) {
		return nullptr;
	}
	Object *api = service(provider);
	if (!api) {
		return nullptr;
	}
	if (provider == "PlayFab") {
		return PlayFab::get_singleton()->is_authenticated() ? api : nullptr;
	}
	if (provider == "ICloud" && String(api->call("get_account_key")).is_empty()) {
		return nullptr;
	}
	if (provider == "Steam") {
		return bool(api->call("isCloudEnabledForApp")) && bool(api->call("isCloudEnabledForAccount")) ? api : nullptr;
	}
	return bool(api->call(provider == "ICloud" ? "is_available" : "is_saved_games_enabled")) ? api : nullptr;
}

PlayerSaves::Backend Purr::backend() const {
	if (provider == "Steam") {
		return PlayerSaves::BACKEND_STEAM;
	}
	if (provider == "ICloud") {
		return PlayerSaves::BACKEND_ICLOUD;
	}
	if (provider == "PlayFab") {
		return PlayerSaves::BACKEND_PLAYFAB;
	}
	return provider == "PlayGames" ? PlayerSaves::BACKEND_PLAY_GAMES : PlayerSaves::BACKEND_LOCAL;
}

void Purr::ensure() {
	if (switching_account) {
		return;
	}
	if (!Engine::get_singleton()->is_editor_hint()) {
		PurrAppWatcher::ensure();
	}
	String selected;
	const String next = identify(selected);
	if (account == next) {
		return;
	}
	switching_account = generation > 0;
	generation++;
	account = next;
	provider = selected;
	busy = again = failed = restored = false;
	pending = 0;
	retry = SaveRetry();
	last_error = String();
	conflicts.clear();
	profiles.clear();
	players.clear();
	remembered.clear();
	archived.clear();
	store.setup(account, provider.is_empty());
	player.instantiate();
	player->kind = LocalPlayer::KIND_PLAYER;
	player->player_name = "Player 1";
	player->saves.instantiate();
	player->saves->generation = generation;
	player->saves->prefix = "m-";
	players.push_back(player);
	const bool sync_controls = !provider.is_empty() && bool(GLOBAL_GET("saves/sync_controls"));
	InputBindings::get_singleton()->set_save_account(sync_controls ? account : String(), sync_controls ? Callable(callable_mp(this, &Purr::bindings_changed)) : Callable());
	if (sync_controls) {
		apply_preferences("m-purr_controls");
	}
	const Callable changed = callable_mp(this, &Purr::option_changed);
	Options *options = Options::get_singleton();
	if (!options->is_connected(SNAME("changed"), changed)) {
		options->connect(SNAME("changed"), changed);
	}
	apply_preferences("m-purr_options", true);
	refresh_profiles();
	restored = provider.is_empty() && account != "playfab_signed_out";
	schedule();
	if (switching_account) {
		switching_account = false;
		LocalPlayers::get_singleton()->emit_signal(SNAME("player_changed"));
	}
}

void Purr::authenticated(const Dictionary &p_result) {
	authenticating = false;
	ensure();
	if (p_result.get("error", "") == "superseded") {
		schedule();
	} else if (!bool(p_result.get("ok", false))) {
		record_failure(p_result);
		Saves::get_singleton()->emit_signal(SNAME("sync_finished"), false);
	}
}

Ref<LocalPlayer> Purr::add_guest(const Ref<LocalPlayer> &p_profile) {
	ensure();
	Ref<LocalPlayer> guest = p_profile;
	if (guest.is_null()) {
		guest.instantiate();
	} else {
		ERR_FAIL_COND_V(!remembered.has(guest), Ref<LocalPlayer>());
	}
	if (!players.has(guest)) {
		players.push_back(guest);
	}
	return guest;
}

void Purr::remove_guest(const Ref<LocalPlayer> &p_guest) {
	ensure();
	ERR_FAIL_COND(p_guest == player);
	players.erase(p_guest);
}

void Purr::remember(const Ref<LocalPlayer> &p_guest, const String &p_name) {
	ensure();
	ERR_FAIL_COND(p_name.is_empty() || !players.has(p_guest) || p_guest->kind != LocalPlayer::KIND_GUEST);
	const String id = new_id();
	ERR_FAIL_COND(id.is_empty());
	p_guest->profile_id = id;
	profiles[id] = p_guest;
	update_profile(p_guest, p_name, false);
}

void Purr::update_profile(const Ref<LocalPlayer> &p_guest, const String &p_name, bool p_archive) {
	ensure();
	const String id = p_guest->profile_id;
	ERR_FAIL_COND(!profiles.has(id) || profiles[id] != p_guest);
	Dictionary details;
	details["name"] = p_name;
	details["archived"] = p_archive;
	if (!save("r" + id, details, details)) {
		if (p_guest->kind == LocalPlayer::KIND_GUEST) {
			profiles.erase(id);
			p_guest->profile_id = String();
		}
		return;
	}
	refresh_profiles();
}

void Purr::refresh_profiles() {
	bool changed = false;
	for (const String &key : keys()) {
		if (!key.begins_with("r")) {
			continue;
		}
		const String id = key.substr(1);
		const Variant data = read(key).get("data", Variant());
		if (data.get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Dictionary details = data;
		Ref<LocalPlayer> &guest = profiles[id];
		if (guest.is_null()) {
			guest.instantiate();
		}
		const String name = details.get("name", "Guest");
		const bool hidden = details.get("archived", false);
		if (guest->saves.is_valid() && guest->player_name == name && guest->archived == hidden) {
			continue;
		}
		changed = true;
		guest->kind = LocalPlayer::KIND_LOCAL_PROFILE;
		guest->player_name = name;
		guest->profile_id = id;
		guest->archived = hidden;
		if (guest->saves.is_null()) {
			guest->saves.instantiate();
			guest->saves->generation = generation;
			guest->saves->prefix = "g" + id + "-";
			apply_preferences(guest->saves->prefix + "purr_controls");
		}
		if (hidden) {
			players.erase(guest);
		}
		remembered.erase(guest);
		archived.erase(guest);
		(hidden ? archived : remembered).push_back(guest);
	}
	if (changed) {
		LocalPlayers::get_singleton()->emit_signal(SNAME("profiles_changed"));
	}
}

PackedStringArray Purr::keys() const {
	PackedStringArray result;
	for (const String &file : store.list()) {
		if (file.ends_with(".save") && valid_key(file.get_basename())) {
			result.push_back(file.get_basename());
		}
	}
	return result;
}

// A device import must never put private account identifiers in a shared
// save. Keep the claim in device storage, independent of backend sync.
Dictionary Purr::device_import(const String &p_id, const String &p_source, bool p_write, const String &p_revision, bool p_claim) {
	Dictionary result;
	result["ok"] = false;
	if (switching_account || !restored || !platform()) {
		result["error"] = "unavailable";
		return result;
	}
	if (p_id.is_empty() || p_source.is_empty() || p_revision.length() > 256) {
		result["error"] = "invalid_import";
		return result;
	}
	PurrSaveStore claims;
	claims.setup("device_imports", true);
	const String name = p_id.sha256_text() + ".claim";
	Dictionary record;
	if (claims.exists(name)) {
		const PackedByteArray bytes = claims.read(name);
		Variant value;
		if (bytes.is_empty() || decode_variant(value, bytes.ptr(), bytes.size(), nullptr, false) != OK || value.get_type() != Variant::DICTIONARY) {
			result["error"] = "unreadable";
			return result;
		}
		record = value;
	}
	const String owner = account.sha256_text();
	if (record.has("owner") && record["owner"] != owner) {
		result["error"] = "other_account";
		return result;
	}
	const String key = (owner + ":" + p_source).sha256_text();
	if (p_write) {
		if (p_claim) {
			record["owner"] = owner;
		}
		if (!p_revision.is_empty()) {
			record[key] = p_revision;
		}
		if (!claims.write(name, pack(record), false)) {
			result["error"] = "write_failed";
			return result;
		}
	}
	result["ok"] = true;
	result["claimed"] = record.has("owner");
	result["revision"] = record.get(key, "");
	return result;
}

// Migration is read-only. Never accept an account identifier or change the
// active session. Include tvOS preference-backed data through the same store.
Dictionary Purr::read_device_slot(const String &p_slot, bool p_signed_out) {
	Dictionary result;
	result["ok"] = false;
	if (!PlayerSaves::is_valid_slot(p_slot) || p_slot == "purr_controls" || p_slot == "purr_options") {
		result["error"] = "invalid_slot";
		return result;
	}
	String owner = "local";
	if (p_signed_out) {
		Object *icloud = service("ICloud");
		const String container = icloud ? String(icloud->call("get_container")) : String();
		if (container.is_empty()) {
			result["error"] = "unavailable";
			return result;
		}
		owner = "icloud_" + container.sha256_text() + "_";
	}
	PurrSaveStore source;
	source.setup(owner, !p_signed_out);
	const String name = "m-" + p_slot + ".save";
	const bool found = source.exists(name);
	if (found) {
		const Dictionary record = unpack(source.read(name));
		if (record.is_empty()) {
			result["error"] = "unreadable";
			return result;
		}
		result["deleted"] = record.get("deleted", false);
		result["revision"] = record["revision"];
		result["data"] = record["data"];
	}
	result["found"] = found;
	result["ok"] = true;
	return result;
}

Dictionary Purr::read(const String &p_key) const {
	return unpack(store.read(p_key + ".save"));
}

bool Purr::save(const String &p_key, const Variant &p_value, const Dictionary &p_summary, bool p_deleted) {
	// Restoring bindings, options and profiles emits signals before player_changed.
	// An autosave from those handlers can still belong to the previous session.
	if (switching_account || account == "playfab_signed_out") {
		return false;
	}
	ERR_FAIL_COND_V(!valid_key(p_key), false);
	Dictionary record = read(p_key);
	if (record.is_empty() && store.exists(p_key + ".save")) {
		return false;
	}
	if (p_deleted) {
		record["deleted"] = true;
	} else {
		record.erase("deleted");
	}
	const String revision = new_id();
	ERR_FAIL_COND_V(revision.is_empty(), false);
	record["revision"] = revision;
	record["data"] = p_value;
	record["summary"] = p_summary;
	if (provider.is_empty()) {
		record["base"] = revision;
	}
	const PackedByteArray bytes = pack(record);
	ERR_FAIL_COND_V_MSG(bytes.is_empty() || !store.write(p_key + ".save", bytes, dirty(record)), false, "Could not write save " + p_key);
	if (!provider.is_empty()) {
		schedule();
	}
	return true;
}

Dictionary Purr::slot_info(const String &p_key) const {
	const Dictionary record = read(p_key);
	Dictionary info;
	info["revision"] = record.get("revision", "");
	info["base"] = record.get("base", "");
	info["deleted"] = record.get("deleted", false);
	info["pending"] = dirty(record);
	info["conflict"] = conflicts.has(p_key);
	info["corrupt"] = record.is_empty() && store.exists(p_key + ".save");
	return info;
}

Dictionary Purr::sync_status() const {
	Dictionary info;
	info["ready"] = restored;
	info["syncing"] = busy || authenticating;
	info["error"] = last_error;
	info["conflicts"] = (int)conflicts.size();
	info["retry_after"] = retry.remaining(OS::get_singleton()->get_ticks_msec());
	Ref<DirAccess> dir = DirAccess::open("user://");
	info["free_bytes"] = dir.is_valid() ? int64_t(dir->get_space_left()) : -1;
#ifdef TVOS_ENABLED
	info["evictable"] = !provider.is_empty();
#else
	info["evictable"] = false;
#endif
	return info;
}

void Purr::record_failure(const Dictionary &p_result) {
	failed = true;
	const String code = p_result.get("error", "failed");
	if (last_error.is_empty() || code == "quota_exceeded") {
		last_error = code;
	}
	if (provider != "ICloud" && provider != "PlayFab") {
		return;
	}
	const double suggested = p_result.get("retry_after", 0.0);
	if (suggested > 0 || code == "offline" || code == "unavailable" || code == "rate_limited" || code == "partial_failure" || code == "conflict") {
		retry.defer(OS::get_singleton()->get_ticks_msec(), suggested);
	}
}

bool Purr::has_pending() const {
	for (const String &key : keys()) {
		if (dirty(read(key))) {
			return true;
		}
	}
	return false;
}

// Options are opt-in so a game's hardware settings stay on the device. A player's
// bindings follow their stable profile ID, independently of controller assignments.
void Purr::option_changed(const String &p_key, const Variant &p_value) {
	const PackedStringArray keys = GLOBAL_GET("saves/synced_options");
	if (applying_preferences || provider.is_empty() || !keys.has(p_key) || p_key.begins_with("display/")) {
		return;
	}
	const uint64_t session_before = generation;
	ensure();
	if (generation != session_before) {
		return;
	}
	Dictionary options = read("m-purr_options").get("data", Dictionary());
	options[p_key] = p_value;
	save("m-purr_options", options, Dictionary());
}

void Purr::bindings_changed(const String &p_name, const Dictionary &p_profile) {
	if (applying_preferences || provider.is_empty()) {
		return;
	}
	const uint64_t session_before = generation;
	ensure();
	if (generation != session_before) {
		return;
	}
	if (p_name == "default") {
		save("m-purr_controls", p_profile, Dictionary());
	} else if (profiles.has(p_name)) {
		save("g" + p_name + "-purr_controls", p_profile, Dictionary());
	}
}

void Purr::apply_preferences(const String &p_key, bool p_reset) {
	if ((provider.is_empty() && account != "playfab_signed_out") || applying_preferences) {
		return;
	}
	const bool controls = p_key == "m-purr_controls" || (p_key.begins_with("g") && p_key.substr(26) == "purr_controls");
	if (!controls && p_key != "m-purr_options") {
		return;
	}
	const Dictionary record = read(p_key);
	if (record.is_empty() && !p_reset) {
		return;
	}
	const Dictionary values = record.get("data", Dictionary());
	applying_preferences = true;
	if (controls && bool(GLOBAL_GET("saves/sync_controls"))) {
		InputBindings::get_singleton()->restore_profile(p_key.begins_with("g") ? p_key.substr(1, 24) : String("default"), values);
	} else if (!controls) {
		Options *options = Options::get_singleton();
		const PackedStringArray keys = GLOBAL_GET("saves/synced_options");
		for (const String &key : keys) {
			if (options->has_option(key) && !key.begins_with("display/")) {
				options->set_value(key, values.get(key, options->get_default(key)));
			}
		}
	}
	applying_preferences = false;
}

void Purr::schedule() {
	if (!again) {
		again = true;
		if (!busy) {
			callable_mp(this, &Purr::begin).call_deferred();
		}
	}
}

void Purr::sync() {
	ensure();
	schedule();
}

bool Purr::retry_due() const {
	return !busy && !authenticating && retry.pending() && retry.due(OS::get_singleton()->get_ticks_msec());
}

void Purr::begin() {
	ensure();
	if (busy || !again) {
		return;
	}
	again = false;
	if (!retry.begin(OS::get_singleton()->get_ticks_msec())) {
		Saves::get_singleton()->emit_signal(SNAME("sync_finished"), false);
		return;
	}
	last_error = String();
	busy = true;
	failed = false;
	Object *api = platform();
	if (!api) {
		busy = false;
		if (provider == "ICloud") {
			Object *icloud = service(provider);
			if (icloud && !authenticating) {
				authenticating = true;
				Signal auth = icloud->call("refresh_account");
				auth.connect(callable_mp(this, &Purr::authenticated), CONNECT_ONE_SHOT);
			}
		} else if (provider == "PlayGames") {
			if (authenticating) {
				return;
			}
			authenticating = true;
			Signal auth = service(provider)->call("authenticate", false);
			auth.connect(callable_mp(this, &Purr::authenticated), CONNECT_ONE_SHOT);
		} else {
			Saves::get_singleton()->emit_signal(SNAME("sync_finished"), provider.is_empty() && account != "playfab_signed_out");
		}
		return;
	}
	if (provider != "Steam") {
		Signal list = provider == "PlayFab" ? PlayFab::get_singleton()->list_files() : Signal(api->call("list_files"));
		list.connect(callable_mp(this, &Purr::listed).bind(generation), CONNECT_ONE_SHOT);
		return;
	}
	Array files;
	const int count = api->call("getFileCount");
	for (int i = 0; i < count; i++) {
		files.push_back(api->call("getFileNameAndSize", i));
	}
	Dictionary result;
	result["ok"] = count >= 0;
	result["files"] = files;
	listed(result, generation);
}

// Never infer an empty account from a failed listing. Compare the revision on which
// the local edit was based with the remote one, independently of device clocks.
void Purr::listed(const Dictionary &p_result, uint64_t p_generation) {
	ensure();
	if (generation != p_generation) {
		return;
	}
	Object *api = platform();
	if (!api || !bool(p_result.get("ok", false)) || p_result.get("files", Variant()).get_type() != Variant::ARRAY) {
		record_failure(p_result);
		finish();
		return;
	}
	const bool steam = provider == "Steam";
	const bool playfab = provider == "PlayFab";
	Dictionary snapshot = p_result.get("snapshot", Dictionary());
	Dictionary uploads;
	Dictionary files;
	for (const Variant &entry : Array(p_result["files"])) {
		if (entry.get_type() != Variant::DICTIONARY || String(Dictionary(entry).get("name", "")).is_empty()) {
			failed = true;
			finish();
			return;
		}
		const Dictionary file = entry;
		const String name = file["name"];
		if (playfab && (!valid_key(name.substr(5)) || !valid_download(name.substr(5), unpack(file["bytes"]), Dictionary(file["metadata"])["revision"]))) {
			last_error = "corrupt";
			failed = true;
			finish();
			return;
		}
		if (name.begins_with("purr_") && valid_key(name.substr(5))) {
			if (files.has(name.substr(5))) {
				failed = true;
				finish();
				return;
			}
			files[name.substr(5)] = file;
		}
	}
	for (const String &key : keys()) {
		if (!files.has(key)) {
			files[key] = Dictionary();
		}
	}

	pending = 1; // Steam calls finish synchronously inside the loop.
	for (const KeyValue<Variant, Variant> &entry : files) {
		if (generation != p_generation) {
			return;
		}
		const String key = entry.key;
		// The profile and its slots arrive independently. Don't report a complete
		// restore while a player's progress would be invisible in the picker.
		if (key.begins_with("g") && !files.has("r" + key.substr(1, 24))) {
			failed = true;
			continue;
		}
		const String name = "purr_" + key;
		const Dictionary local = read(key);
		const Dictionary file = entry.value;
		String remote = Dictionary(file.get("metadata", Dictionary())).get("revision", "");
		PackedByteArray bytes;
		if (steam && !file.is_empty()) {
			const int size = file.get("size", 0);
			if (size <= 0) {
				failed = true;
				continue;
			}
			const Dictionary result = api->call("fileRead", name, size);
			bytes = result.get("buf", PackedByteArray());
			if (int(result.get("ret", 0)) != size || bytes.size() != size) {
				failed = true;
				continue;
			}
			remote = unpack(bytes).get("revision", "");
		}
		const String revision = local.get("revision", "");
		const String base = local.get("base", "");
		if (!file.is_empty() && remote.is_empty()) {
			failed = true;
			continue;
		}
		if (remote == revision && !remote.is_empty()) {
			conflicts.erase(key);
			if (dirty(local)) {
				pending++;
				Dictionary ok;
				ok["ok"] = true;
				transferred(ok, generation, key, revision, true);
			}
			continue;
		}
		const bool upload = file.is_empty() || remote == base;
		if (upload && local.is_empty()) {
			last_error = "corrupt";
			failed = true;
			continue;
		}
		pending++;
		if (upload) {
			bytes = pack(local);
		}
		if (playfab) {
			if (upload) {
				Dictionary slot;
				slot["revision"] = revision;
				slot["contents"] = CoreBind::Marshalls::get_singleton()->raw_to_base64(bytes);
				snapshot[name] = slot;
				uploads[key] = revision;
			} else {
				Dictionary downloaded;
				downloaded["ok"] = true;
				downloaded["data"] = file["bytes"];
				transferred(downloaded, generation, key, remote, false);
			}
		} else if (steam) {
			Dictionary result;
			result["ok"] = !upload || bool(api->call("fileWrite", name, bytes, bytes.size()));
			result["data"] = bytes;
			transferred(result, generation, key, upload ? revision : remote, upload);
		} else {
			Dictionary metadata;
			metadata["revision"] = revision;
			metadata["purr_base"] = remote;
			Signal done = upload ? api->call("save_file", name, bytes, metadata) : api->call("load_file", name);
			done.connect(callable_mp(this, &Purr::transferred).bind(generation, key, upload ? revision : remote, upload), CONNECT_ONE_SHOT);
		}
	}
	if (generation == p_generation && !uploads.is_empty()) {
		Signal done = PlayFab::get_singleton()->upload(snapshot, p_result["version"]);
		done.connect(callable_mp(this, &Purr::uploaded).bind(generation, uploads), CONNECT_ONE_SHOT);
	}
	if (generation == p_generation && --pending == 0) {
		finish();
	}
}

void Purr::uploaded(const Dictionary &p_result, uint64_t p_generation, const Dictionary &p_revisions) {
	for (const KeyValue<Variant, Variant> &item : p_revisions) {
		if (generation != p_generation) {
			return;
		}
		transferred(p_result, p_generation, item.key, item.value, true);
	}
}

void Purr::transferred(const Dictionary &p_result, uint64_t p_generation, const String &p_key, const String &p_revision, bool p_upload) {
	ensure();
	if (p_generation != generation) {
		return;
	}
	Dictionary local = read(p_key);
	Dictionary record;
	if (!bool(p_result.get("ok", false)) || (p_upload && local.is_empty())) {
		record_failure(p_result);
	} else if (p_upload) {
		record = local;
		record["base"] = p_revision;
	} else {
		Dictionary remote = unpack(p_result.get("data", PackedByteArray()));
		// A listing can race a second device's write. Retry with a fresh listing
		// instead of presenting a different revision as the one we inspected.
		if (!valid_download(p_key, remote, p_revision)) {
			failed = true;
		} else if (dirty(local) && local.get("base", "") == p_revision) {
			// The player chose the local copy while this retry was downloading.
			schedule();
		} else if (dirty(local) && remote["revision"] != local.get("revision", "")) {
			conflicts[p_key] = remote;
		} else {
			record = remote;
			record["base"] = record["revision"];
		}
	}
	if (!record.is_empty()) {
		const String file = p_key + ".save";
		if (local.is_empty() && store.exists(file) && !store.preserve(file)) {
			last_error = "corrupt";
			failed = true;
		} else if (!store.write(file, pack(record), dirty(record))) {
			failed = true;
		} else if (!dirty(record)) {
			conflicts.erase(p_key);
			if (!p_upload) {
				apply_preferences(p_key);
			}
			notify_slot(p_key);
		}
	}
	if (generation == p_generation && --pending == 0) {
		finish();
	}
}

void Purr::notify_slot(const String &p_key, const Dictionary &p_remote) {
	if (p_key.begins_with("r")) {
		if (!p_remote.is_empty()) {
			LocalPlayers::get_singleton()->emit_signal(SNAME("profile_conflict"), p_key.substr(1), read(p_key)["summary"], Dictionary(p_remote["summary"]).duplicate(true));
		}
		return;
	}
	const bool main = p_key.begins_with("m-");
	const String id = p_key.substr(1, 24);
	if (!main && !profiles.has(id)) {
		return;
	}
	const Ref<PlayerSaves> saves = (main ? player : profiles[id])->saves;
	const String slot = p_key.trim_prefix(saves->prefix);
	if (p_remote.is_empty()) {
		saves->emit_signal(SNAME("synced"), slot);
		if (main && saves->generation == generation) {
			Saves::get_singleton()->emit_signal(SNAME("synced"), slot);
		}
	} else {
		const Dictionary summary = read(p_key)["summary"];
		saves->emit_signal(SNAME("conflict"), slot, summary.duplicate(true), Dictionary(p_remote["summary"]).duplicate(true));
		if (main && saves->generation == generation && conflicts.has(p_key)) {
			Saves::get_singleton()->emit_signal(SNAME("conflict"), slot, summary, Dictionary(p_remote["summary"]).duplicate(true));
		}
	}
}

void Purr::resolve(const String &p_key, bool p_keep) {
	ensure();
	ERR_FAIL_COND(!conflicts.has(p_key));
	const Dictionary remote = conflicts[p_key];
	Dictionary chosen = p_keep ? read(p_key) : remote;
	ERR_FAIL_COND_MSG(chosen.is_empty(), "The local save is no longer available.");
	chosen["base"] = remote["revision"];
	ERR_FAIL_COND(!store.write(p_key + ".save", pack(chosen), p_keep));
	conflicts.erase(p_key);
	refresh_profiles();
	if (p_keep) {
		schedule();
	} else {
		apply_preferences(p_key);
		notify_slot(p_key);
	}
}

void Purr::finish() {
	const uint64_t completed = generation;
	busy = false;
	restored = restored || !failed;
	if (!failed) {
		retry = SaveRetry();
	} else if (last_error.is_empty()) {
		last_error = "failed";
	}
	refresh_profiles();
	for (const Variant &key : conflicts.keys()) {
		if (completed == generation && conflicts.has(key)) {
			notify_slot(key, conflicts[key]);
		}
	}
	if (completed != generation) {
		return;
	}
	Saves::get_singleton()->emit_signal(SNAME("sync_finished"), !failed && conflicts.is_empty());
	if (again) {
		callable_mp(this, &Purr::begin).call_deferred();
	}
}
