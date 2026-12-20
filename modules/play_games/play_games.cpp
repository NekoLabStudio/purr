#include "play_games.h"
#include "modules/purr/purr.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/json.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

PlayGames *PlayGames::singleton = nullptr;

void PlayGamesCall::_bind_methods() {
	ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
}

namespace {

// Saved games' names may only use letters, digits and "-._~", up to 100 characters: anything
// else is written as ~ and its UTF-8 bytes in hex.
String encode_name(const String &p_name) {
	const CharString utf8 = p_name.utf8();
	String encoded;
	for (int i = 0; i < utf8.length(); i++) {
		const uint8_t c = utf8[i];
		if (is_ascii_alphanumeric_char(c) || c == '-' || c == '.' || c == '_') {
			encoded += String::chr(c);
		} else {
			encoded += "~" + String::num_int64(c, 16, true).lpad(2, "0");
		}
	}
	return encoded;
}

String decode_name(const String &p_name) {
	CharString utf8;
	for (int i = 0; i < p_name.length(); i++) {
		if (p_name[i] == '~' && i + 2 < p_name.length()) {
			utf8 += (char)p_name.substr(i + 1, 2).hex_to_int();
			i += 2;
		} else {
			utf8 += (char)p_name[i];
		}
	}
	return String::utf8(utf8.get_data());
}

// The file’s metadata travels as JSON in the saved game's description.
Dictionary metadata_of(const Dictionary &p_file) {
	// Other snapshots can use a plain text description.
	Ref<JSON> json;
	json.instantiate();
	if (json->parse(p_file.get("description", "")) != OK) {
		return Dictionary();
	}
	const Variant parsed = json->get_data();
	return parsed.get_type() == Variant::DICTIONARY ? Dictionary(parsed) : Dictionary();
}

} // namespace

PlayGames::PlayGames() {
	singleton = this;
}

PlayGames::~PlayGames() {
	singleton = nullptr;
}

Object *PlayGames::android() const {
	return Engine::get_singleton()->has_singleton("PlayGamesAndroid") ? Engine::get_singleton()->get_singleton_object("PlayGamesAndroid") : nullptr;
}

// Godot registers Java plugins after the modules, so the plugin is looked up when first used.
bool PlayGames::connect_android() {
	Object *plugin = android();
	if (!plugin) {
		return false;
	}
	const Callable on_finished = callable_mp(this, &PlayGames::finished);
	if (!plugin->is_connected(SNAME("finished"), on_finished)) {
		plugin->connect(SNAME("finished"), on_finished, CONNECT_DEFERRED);
		if (plugin->has_signal("resumed")) {
			plugin->connect("resumed", callable_mp(this, &PlayGames::resumed), CONNECT_DEFERRED);
		}
	}
	return true;
}

void PlayGames::resumed() {
	if (authentication.is_null()) {
		if (!is_available() && is_authenticated()) {
			Purr::get_singleton()->play_games_identity(player_id, true);
			player_id = String();
			player_name = String();
			emit_signal(SNAME("authentication_changed"));
		} else {
			authenticate(false);
		}
	}
}

bool PlayGames::is_available() const {
	return android() && bool(android()->call("servicesAvailable")) && !String(GLOBAL_GET("play_games/app_id")).strip_edges().is_empty();
}

bool PlayGames::is_saved_games_enabled() const {
	return is_authenticated() && is_available() && (bool)GLOBAL_GET("play_games/saved_games");
}

bool PlayGames::is_authenticated() const {
	return !player_id.is_empty();
}

int PlayGames::begin_call(Ref<PlayGamesCall> &r_call, bool p_player_specific) {
	r_call.instantiate();
	if (p_player_specific) {
		r_call->player_id = player_id;
	}
	const int id = next_call_id++;
	pending[id] = r_call;
	return id;
}

// Fails a call before it starts; deferred so the caller can connect to the signal first.
Signal PlayGames::fail_now(const String &p_error) {
	Ref<PlayGamesCall> call;
	const int id = begin_call(call, false);
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_error;
	if (p_error == "not_configured") {
		result["message"] = "Set play_games/server_client_id before requesting a server auth code.";
	} else if (p_error == "not_signed_in") {
		result["message"] = "Sign in to Play Games first.";
	} else {
		result["message"] = "Play Games or the requested feature is unavailable.";
	}
	callable_mp(this, &PlayGames::finished).call_deferred(id, result);
	return Signal(call.ptr(), SNAME("completed"));
}

void PlayGames::finished(int p_call_id, const Dictionary &p_result) {
	if (!pending.has(p_call_id)) {
		return;
	}
	const Ref<PlayGamesCall> call = pending[p_call_id];
	pending.erase(p_call_id);
	// Java may have finished for the previous player before Godot dispatches the result.
	if (!call->player_id.is_empty() && call->player_id != player_id) {
		Dictionary changed;
		changed["ok"] = false;
		changed["error"] = "account_changed";
		changed["message"] = "The Play Games player changed during the request.";
		call->emit_signal(SNAME("completed"), changed);
		return;
	}
	if (p_result.get("error", "") == "account_changed" && p_call_id > last_authentication) {
		deferred_player = String();
		deferred_writes.clear();
		player_id = String();
		player_name = String();
		Purr::get_singleton()->play_games_identity(String(), false);
		emit_signal(SNAME("authentication_changed"));
	}
	if (p_result.has("snapshot_name")) {
		Dictionary snapshot = p_result.duplicate();
		snapshot["name"] = decode_name(snapshot["snapshot_name"]);
		snapshot.erase("snapshot_name");
		if (snapshot.has("conflict_id")) {
			emit_signal(SNAME("snapshot_conflict"), snapshot);
		}
		call->emit_signal(SNAME("completed"), snapshot);
		return;
	}
	call->emit_signal(SNAME("completed"), p_result);
}

// Signing in.

Signal PlayGames::authenticate(bool p_interactive) {
	// A background save must not start a second sign-in over the game's prompt.
	if (!p_interactive && authentication.is_valid()) {
		return Signal(authentication.ptr(), SNAME("completed"));
	}
	if (!is_available() || !connect_android()) {
		return fail_now("unavailable");
	}
	Ref<PlayGamesCall> android_call;
	const int id = begin_call(android_call, false);
	Ref<PlayGamesCall> call;
	call.instantiate();
	last_authentication = id;
	authentication = call;
	android_call->connect(SNAME("completed"), callable_mp(this, &PlayGames::signed_in).bind(call), CONNECT_ONE_SHOT);
	android()->call("setConflictPolicy", int(GLOBAL_GET("play_games/conflict_policy")));
	android()->call("signIn", id, p_interactive);
	return Signal(call.ptr(), SNAME("completed"));
}

void PlayGames::signed_in(const Dictionary &p_result, const Ref<PlayGamesCall> &p_call) {
	if (p_call != authentication) {
		Dictionary superseded;
		superseded["ok"] = false;
		superseded["error"] = "superseded";
		superseded["message"] = "A newer Play Games sign-in has started.";
		p_call->emit_signal(SNAME("completed"), superseded);
		return;
	}
	authentication.unref();
	const String old_player = player_id;
	player_id = p_result.get("ok", false) ? String(p_result.get("player_id", "")) : String();
	player_name = is_authenticated() ? String(p_result.get("player_name", "")) : String();
	const String error = p_result.get("error", "");
	const bool offline = error == "unavailable" || error == "player_unavailable";
	// A temporary failure clears the public ID. Keep the queue tied to its
	// original owner across retries, even when old_player is now empty.
	if (!offline && !deferred_writes.is_empty()) {
		const bool same_player = is_authenticated() && player_id == deferred_player;
		const Vector<Callable> writes = deferred_writes;
		deferred_writes.clear();
		deferred_player = String();
		if (same_player) {
			for (const Callable &write : writes) {
				write.call();
			}
		}
	}
	Purr::get_singleton()->play_games_identity(offline ? old_player : player_id, offline);
	if (old_player != player_id) {
		emit_signal(SNAME("authentication_changed"));
	}
	if (p_result.get("ok", false) && !is_authenticated()) {
		Dictionary invalid;
		invalid["ok"] = false;
		invalid["error"] = "not_signed_in";
		invalid["message"] = "Play Games returned no player ID.";
		p_call->emit_signal(SNAME("completed"), invalid);
		return;
	}
	p_call->emit_signal(SNAME("completed"), p_result);
}

Signal PlayGames::request_server_auth_code() {
	const String client_id = String(GLOBAL_GET("play_games/server_client_id")).strip_edges();
	if (!is_authenticated() || client_id.is_empty() || !connect_android()) {
		return fail_now(client_id.is_empty() ? "not_configured" : "not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int id = begin_call(call);
	android()->call("requestServerAuthCode", id, client_id);
	return Signal(call.ptr(), SNAME("completed"));
}

Signal PlayGames::get_player(const String &p_player_id) {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("loadPlayerProfile", call_id, p_player_id);
	return Signal(call.ptr(), SNAME("completed"));
}

void PlayGames::show_player(const String &p_player_id) {
	if (is_authenticated() && android()) {
		android()->call("showProfile", p_player_id);
	}
}

Signal PlayGames::get_events() {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("loadEvents", call_id);
	return Signal(call.ptr(), SNAME("completed"));
}

// Java suspends submissions during sign-in. Hold writes for the last known
// player until the latest sign-in confirms that it is still their session.
template <typename... Args>
void PlayGames::write_progress(const StringName &p_method, const Args &...p_args) {
	Object *plugin = android();
	if (!is_authenticated() || !plugin) {
		return;
	}
	if (authentication.is_valid()) {
		deferred_player = player_id;
		deferred_writes.push_back(Callable(plugin, p_method).bind(p_args...));
	} else {
		plugin->call(p_method, p_args...);
	}
}

void PlayGames::increment_event(const String &p_event_id, int p_amount) {
	write_progress(SNAME("incrementEvent"), p_event_id, p_amount);
}

void PlayGames::reveal_achievement(const String &p_id) {
	write_progress(SNAME("reveal"), p_id);
}

Signal PlayGames::get_player_stats() {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("statistics", call_id);
	return Signal(call.ptr(), SNAME("completed"));
}

Signal PlayGames::request_recall_access() {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("recall", call_id);
	return Signal(call.ptr(), SNAME("completed"));
}

Signal PlayGames::get_leaderboards() {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("leaderboards", call_id);
	return Signal(call.ptr(), SNAME("completed"));
}

Signal PlayGames::get_player_score(const String &p_leaderboard_id, TimeSpan p_span, bool p_friends) {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("playerScore", call_id, p_leaderboard_id, p_span, p_friends);
	return Signal(call.ptr(), SNAME("completed"));
}

Signal PlayGames::get_save_limits() {
	if (!is_saved_games_enabled() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("saveLimits", call_id);
	return Signal(call.ptr(), SNAME("completed"));
}

Signal PlayGames::show_saved_games(const String &p_title) {
	if (!is_saved_games_enabled() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("pickSave", call_id, p_title);
	return Signal(call.ptr(), SNAME("completed"));
}

Signal PlayGames::resolve_snapshot(const String &p_conflict_id, bool p_use_second) {
	if (!is_saved_games_enabled() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	resolve_after_sign_in(Dictionary(), call_id, p_conflict_id, p_use_second);
	return Signal(call.ptr(), SNAME("completed"));
}

void PlayGames::resolve_after_sign_in(const Dictionary &p_result, int p_id, const String &p_conflict_id, bool p_use_second) {
	const Ref<PlayGamesCall> call = pending[p_id];
	if (!p_result.is_empty() && !bool(p_result.get("ok", false))) {
		// Report the sign-in failure without consuming the native conflict.
		pending.erase(p_id);
		call->emit_signal(SNAME("completed"), p_result);
	} else if (call->player_id != player_id) {
		finished(p_id, Dictionary()); // Reuse the account_changed reply.
	} else if (authentication.is_valid()) {
		authentication->connect(SNAME("completed"), callable_mp(this, &PlayGames::resolve_after_sign_in).bind(p_id, p_conflict_id, p_use_second), CONNECT_ONE_SHOT);
	} else {
		android()->call("resolveSnapshot", p_id, p_conflict_id, p_use_second);
	}
}

Signal PlayGames::get_next_scores(int p_count) {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int call_id = begin_call(call);
	android()->call("nextScores", call_id, CLAMP(p_count, 1, 25));
	return Signal(call.ptr(), SNAME("completed"));
}

// Achievements and leaderboards.

void PlayGames::unlock_achievement(const String &p_id) {
	write_progress(SNAME("unlockAchievement"), p_id);
}

void PlayGames::increment_achievement(const String &p_id, int p_steps) {
	write_progress(SNAME("incrementAchievement"), p_id, p_steps);
}

void PlayGames::set_achievement_steps(const String &p_id, int p_steps) {
	write_progress(SNAME("setAchievementSteps"), p_id, p_steps);
}

// {"achievements": {id: {"unlocked", "current_steps", "total_steps"}}}, steps 0 for achievements
// that aren't incremental.
Signal PlayGames::get_achievements() {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int id = begin_call(call);
	android()->call("loadAchievements", id);
	return Signal(call.ptr(), SNAME("completed"));
}

// {"scores": [{"rank", "name", "score", "player"}]}: "global", "friends" or "around_player".
Signal PlayGames::get_scores(const String &p_leaderboard_id, Scope p_scope, int p_count, TimeSpan p_span) {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int id = begin_call(call);
	android()->call("loadScores", id, p_leaderboard_id, int(p_scope), CLAMP(p_count, 1, 25), int(p_span));
	return Signal(call.ptr(), SNAME("completed"));
}

// {"friends": [{"id", "name"}]}: asks the player to share their friends the first time.
Signal PlayGames::load_friends() {
	if (!is_authenticated() || !connect_android()) {
		return fail_now("not_signed_in");
	}
	Ref<PlayGamesCall> call;
	const int id = begin_call(call);
	android()->call("loadFriends", id);
	return Signal(call.ptr(), SNAME("completed"));
}

void PlayGames::submit_score(const String &p_leaderboard_id, int64_t p_score, const String &p_tag) {
	write_progress(SNAME("submitScore"), p_leaderboard_id, p_score, p_tag);
}

void PlayGames::show_achievements() {
	if (is_authenticated()) {
		android()->call("showAchievements");
	}
}

void PlayGames::show_leaderboard(const String &p_leaderboard_id) {
	if (is_authenticated()) {
		android()->call("showLeaderboard", p_leaderboard_id);
	}
}

// Saved games.

Signal PlayGames::save_file(const String &p_name, const PackedByteArray &p_data, const Dictionary &p_metadata) {
	if (p_name.is_empty() || encode_name(p_name).length() > 100) {
		return fail_now("invalid_name");
	}
	if (!is_saved_games_enabled()) {
		return fail_now("unavailable");
	}
	Ref<PlayGamesCall> call;
	const int id = begin_call(call);
	if (p_metadata.has("cover_png")) {
		Dictionary metadata = p_metadata.duplicate();
		Variant cover = metadata["cover_png"];
		metadata.erase("cover_png");
		android()->call("saveWithCover", id, encode_name(p_name), p_data, JSON::stringify(metadata), player_id, PackedByteArray(cover));
	} else {
		android()->call("saveFile", id, encode_name(p_name), p_data, JSON::stringify(p_metadata), player_id);
	}
	return Signal(call.ptr(), SNAME("completed"));
}

Signal PlayGames::load_file(const String &p_name) {
	if (p_name.is_empty() || encode_name(p_name).length() > 100) {
		return fail_now("invalid_name");
	}
	if (!is_saved_games_enabled()) {
		return fail_now("unavailable");
	}
	Ref<PlayGamesCall> android_call;
	const int id = begin_call(android_call);
	Ref<PlayGamesCall> call;
	call.instantiate();
	android_call->connect(SNAME("completed"), callable_mp(this, &PlayGames::file_loaded).bind(call), CONNECT_ONE_SHOT);
	android()->call("loadFile", id, encode_name(p_name), player_id);
	return Signal(call.ptr(), SNAME("completed"));
}

void PlayGames::file_loaded(const Dictionary &p_result, const Ref<PlayGamesCall> &p_call) {
	Dictionary result = p_result.duplicate();
	if (bool(result.get("ok", false))) {
		result["metadata"] = metadata_of(p_result);
	}
	result.erase("description");
	p_call->emit_signal(SNAME("completed"), result);
}

Signal PlayGames::list_files() {
	if (!is_saved_games_enabled()) {
		return fail_now("unavailable");
	}
	Ref<PlayGamesCall> android_call;
	const int id = begin_call(android_call);
	Ref<PlayGamesCall> call;
	call.instantiate();
	android_call->connect(SNAME("completed"), callable_mp(this, &PlayGames::file_listed).bind(call), CONNECT_ONE_SHOT);
	android()->call("listFiles", id, player_id);
	return Signal(call.ptr(), SNAME("completed"));
}

void PlayGames::file_listed(const Dictionary &p_result, const Ref<PlayGamesCall> &p_call) {
	Dictionary result = p_result.duplicate();
	if (!bool(result.get("ok", false))) {
		p_call->emit_signal(SNAME("completed"), result);
		return;
	}
	Array files;
	const Variant listing = p_result.get("files", Variant());
	bool complete = listing.get_type() == Variant::ARRAY;
	for (const Variant &entry : complete ? Array(listing) : Array()) {
		if (entry.get_type() != Variant::DICTIONARY || String(Dictionary(entry).get("name", "")).is_empty()) {
			complete = false;
			break;
		}
		const Dictionary file = entry;
		Dictionary listed = file.duplicate();
		listed.erase("description");
		listed["name"] = decode_name(file.get("name", ""));
		listed["modified"] = file.get("modified", 0);
		listed["metadata"] = metadata_of(file);
		files.push_back(listed);
	}
	if (!complete) {
		result["ok"] = false;
		result["error"] = "invalid_listing";
		result["message"] = "Play Games returned an incomplete list of saved games.";
	}
	result["files"] = files;
	p_call->emit_signal(SNAME("completed"), result);
}

Signal PlayGames::delete_file(const String &p_name) {
	if (p_name.is_empty() || encode_name(p_name).length() > 100) {
		return fail_now("invalid_name");
	}
	if (!is_saved_games_enabled()) {
		return fail_now("unavailable");
	}
	Ref<PlayGamesCall> call;
	const int id = begin_call(call);
	android()->call("deleteFile", id, encode_name(p_name), player_id);
	return Signal(call.ptr(), SNAME("completed"));
}

void PlayGames::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_player", "player_id"), &PlayGames::get_player);
	ClassDB::bind_method(D_METHOD("show_player", "player_id"), &PlayGames::show_player);
	ClassDB::bind_method(D_METHOD("get_events"), &PlayGames::get_events);
	ClassDB::bind_method(D_METHOD("increment_event", "event_id", "amount"), &PlayGames::increment_event);
	ClassDB::bind_method(D_METHOD("reveal_achievement", "id"), &PlayGames::reveal_achievement);
	ClassDB::bind_method(D_METHOD("get_player_stats"), &PlayGames::get_player_stats);
	ClassDB::bind_method(D_METHOD("request_recall_access"), &PlayGames::request_recall_access);
	ClassDB::bind_method(D_METHOD("get_leaderboards"), &PlayGames::get_leaderboards);
	ClassDB::bind_method(D_METHOD("get_player_score", "leaderboard_id", "span", "friends"), &PlayGames::get_player_score);
	ClassDB::bind_method(D_METHOD("get_save_limits"), &PlayGames::get_save_limits);
	ClassDB::bind_method(D_METHOD("show_saved_games", "title"), &PlayGames::show_saved_games);
	ClassDB::bind_method(D_METHOD("resolve_snapshot", "conflict_id", "use_second"), &PlayGames::resolve_snapshot);
	ClassDB::bind_method(D_METHOD("get_next_scores", "count"), &PlayGames::get_next_scores);
	ADD_SIGNAL(MethodInfo("authentication_changed"));
	ADD_SIGNAL(MethodInfo("snapshot_conflict", PropertyInfo(Variant::DICTIONARY, "conflict")));
	BIND_ENUM_CONSTANT(DAILY);
	BIND_ENUM_CONSTANT(WEEKLY);
	BIND_ENUM_CONSTANT(ALL_TIME);
	ClassDB::bind_method(D_METHOD("is_available"), &PlayGames::is_available);
	ClassDB::bind_method(D_METHOD("authenticate", "interactive"), &PlayGames::authenticate, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("is_authenticated"), &PlayGames::is_authenticated);
	ClassDB::bind_method(D_METHOD("get_player_name"), &PlayGames::get_player_name);
	ClassDB::bind_method(D_METHOD("get_player_id"), &PlayGames::get_player_id);
	ClassDB::bind_method(D_METHOD("request_server_auth_code"), &PlayGames::request_server_auth_code);
	ClassDB::bind_method(D_METHOD("unlock_achievement", "id"), &PlayGames::unlock_achievement);
	ClassDB::bind_method(D_METHOD("increment_achievement", "id", "steps"), &PlayGames::increment_achievement);
	ClassDB::bind_method(D_METHOD("set_achievement_steps", "id", "steps"), &PlayGames::set_achievement_steps);
	ClassDB::bind_method(D_METHOD("get_achievements"), &PlayGames::get_achievements);
	ClassDB::bind_method(D_METHOD("get_scores", "leaderboard_id", "scope", "count", "span"), &PlayGames::get_scores, DEFVAL(SCOPE_GLOBAL), DEFVAL(10), DEFVAL(ALL_TIME));
	ClassDB::bind_method(D_METHOD("submit_score", "leaderboard_id", "score", "tag"), &PlayGames::submit_score, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("show_achievements"), &PlayGames::show_achievements);
	ClassDB::bind_method(D_METHOD("show_leaderboard", "leaderboard_id"), &PlayGames::show_leaderboard, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("load_friends"), &PlayGames::load_friends);
	ClassDB::bind_method(D_METHOD("is_saved_games_enabled"), &PlayGames::is_saved_games_enabled);
	ClassDB::bind_method(D_METHOD("save_file", "name", "data", "metadata"), &PlayGames::save_file, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("load_file", "name"), &PlayGames::load_file);
	ClassDB::bind_method(D_METHOD("list_files"), &PlayGames::list_files);
	ClassDB::bind_method(D_METHOD("delete_file", "name"), &PlayGames::delete_file);

	BIND_ENUM_CONSTANT(SCOPE_GLOBAL);
	BIND_ENUM_CONSTANT(SCOPE_FRIENDS);
	BIND_ENUM_CONSTANT(SCOPE_AROUND_PLAYER);
}
