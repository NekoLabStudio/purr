#include "playfab.h"

#include "playfab_multiplayer_peer.h"
#include "purr.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/core_bind.h"
#include "core/io/json.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "scene/main/http_request.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"

PlayFab *PlayFab::singleton = nullptr;

namespace {
Dictionary failure(const String &p_code, const String &p_message) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_code;
	result["message"] = p_message;
	return result;
}

Signal deferred(const Dictionary &p_result) {
	Ref<StoreCall> call;
	call.instantiate();
	callable_mp_static(&StoreCall::finish).call_deferred(p_result, call);
	return Signal(call.ptr(), "completed");
}

Object *steam() {
	Engine *engine = Engine::get_singleton();
	return engine->has_singleton("Steam") ? engine->get_singleton_object("Steam") : nullptr;
}

Dictionary object(const Dictionary &p_data, const String &p_key) {
	const Variant value = p_data.get(p_key, Variant());
	return value.get_type() == Variant::DICTIONARY ? Dictionary(value) : Dictionary();
}

String field(const Dictionary &p_data, const String &p_key) {
	const Variant value = p_data.get(p_key, Variant());
	return value.get_type() == Variant::STRING ? String(value) : String();
}
} //namespace

PlayFab::PlayFab() {
	singleton = this;
	GLOBAL_DEF_BASIC("playfab/title_id", "");
	GLOBAL_DEF("playfab/telemetry_enabled", false);
	GLOBAL_DEF(PropertyInfo(Variant::INT, "playfab/event_batch_size", PROPERTY_HINT_RANGE, "1,100"), 10);
	title = String(GLOBAL_GET("playfab/title_id")).strip_edges();
}

PlayFab::~PlayFab() {
	if (peer) {
		peer->close();
	}
	singleton = nullptr;
}

bool PlayFab::is_available() const {
	return !title.is_empty() && title[0] != '+' && title[0] != '-' && title.length() <= 32 && title.is_valid_hex_number(false);
}

Dictionary PlayFab::entity() const {
	Dictionary key;
	key["Id"] = entity_id;
	key["Type"] = "title_player_account";
	return key;
}

String PlayFab::account_key() const {
	return "playfab_" + (title.to_upper() + ":" + player_id).sha256_text();
}

// Defer even immediate failures so callers can always await the result.
Signal PlayFab::post(const String &p_route, const Dictionary &p_body, Auth p_auth) {
	if (!is_available()) {
		return deferred(failure("unconfigured", "Set playfab/title_id to the hexadecimal title ID."));
	}
	if (p_auth != LOGIN && !is_authenticated()) {
		return deferred(failure("signed_out", "Sign in to PlayFab first."));
	}
	Ref<StoreCall> call;
	call.instantiate();
	callable_mp(this, &PlayFab::start).call_deferred(p_route, JSON::stringify(p_body), int(p_auth), generation, call);
	return Signal(call.ptr(), "completed");
}

void PlayFab::start(const String &p_route, const String &p_body, int p_auth, uint64_t p_generation, Ref<StoreCall> p_call) {
	if (p_generation != generation) {
		StoreCall::finish(failure("superseded", "The player changed."), p_call);
		return;
	}
	if (p_route.begins_with("Event/") && !bool(GLOBAL_GET("playfab/telemetry_enabled"))) {
		StoreCall::finish(failure("disabled", "Telemetry is disabled."), p_call);
		return;
	}
	SceneTree *tree = SceneTree::get_singleton();
	if (!tree || !tree->get_root()) {
		StoreCall::finish(failure("unavailable", "A running scene tree is required."), p_call);
		return;
	}
	String url = "https://" + title + ".playfabapi.com/";
#ifdef TOOLS_ENABLED
	// Reserved fixture title. Exports never accept a custom endpoint.
	if (title == "0000000000000000") {
		int port = OS::get_singleton()->get_environment("PURR_PLAYFAB_TEST_PORT").to_int();
		if (port > 0 && port <= 65535) {
			url = "http://127.0.0.1:" + itos(port) + "/";
		}
	}
#endif
	Vector<String> headers;
	headers.push_back("Content-Type: application/json");
	if (p_auth == CLIENT) {
		headers.push_back("X-Authorization: " + session);
	}
	if (p_auth == ENTITY) {
		headers.push_back("X-EntityToken: " + token);
	}
	HTTPRequest *http = memnew(HTTPRequest);
	http->set_process_mode(Node::PROCESS_MODE_ALWAYS);
	http->set_max_redirects(0);
	http->set_timeout(25);
	http->set_body_size_limit(8 * 1024 * 1024);
	tree->get_root()->add_child(http, false, Node::INTERNAL_MODE_BACK);
	http->connect("request_completed", callable_mp(this, &PlayFab::completed).bind(http->get_instance_id(), p_generation, p_call), CONNECT_ONE_SHOT);
	if (http->request(url + p_route, headers, HTTPClient::METHOD_POST, p_body) != OK) {
		http->queue_free();
		StoreCall::finish(failure("offline", "Could not start the PlayFab request."), p_call);
	}
}

void PlayFab::completed(int p_result, int p_status, const PackedStringArray &p_headers, const PackedByteArray &p_body, ObjectID p_node, uint64_t p_generation, Ref<StoreCall> p_call) {
	if (Node *node = Object::cast_to<Node>(ObjectDB::get_instance(p_node))) {
		node->queue_free();
	}
	if (p_generation != generation) {
		StoreCall::finish(failure("superseded", "The player changed."), p_call);
		return;
	}
	if (p_result != HTTPRequest::RESULT_SUCCESS) {
		StoreCall::finish(failure("offline", "PlayFab did not return a complete response."), p_call);
		return;
	}
	JSON json;
	Dictionary reply;
	if (!p_body.is_empty() && json.parse(String::utf8((const char *)p_body.ptr(), p_body.size())) == OK && json.get_data().get_type() == Variant::DICTIONARY) {
		reply = json.get_data();
	}
	Dictionary result;
	if (p_status == 200 && int(reply.get("code", 0)) == 200 && reply.get("data", Variant()).get_type() == Variant::DICTIONARY) {
		result["ok"] = true;
		result["data"] = reply["data"];
	} else {
		String error = field(reply, "error");
		String code = "failed";
		if (p_status == 429) {
			code = "rate_limited";
		} else if (p_status >= 500) {
			code = "unavailable";
		} else if (p_status == 401 || error == "InvalidSessionTicket" || error == "EntityTokenExpired" || error == "EntityTokenInvalid" || error == "EntityTokenRevoked" || error == "AuthTokenExpired") {
			code = "session_expired";
		} else if (error.contains("VersionMismatch") || error.contains("ConcurrentEdit")) {
			code = "conflict";
		} else if (error.contains("LimitExceeded") || error.contains("TooLarge")) {
			code = "quota_exceeded";
		} else if (error.is_empty()) {
			code = "invalid_response";
		}
		result = failure(code, error.is_empty() ? "Unexpected PlayFab response (HTTP " + itos(p_status) + ")." : error);
		result["service_error"] = error;
		for (const String &header : p_headers) {
			if (header.to_lower().begins_with("retry-after:")) {
				result["retry_after"] = header.get_slice(":", 1).to_float();
			}
		}
		if (code == "session_expired" && is_authenticated()) {
			session = String();
			token = String();
			generation++;
			events.clear();
			flush_at = 0;
			if (peer) {
				peer->close();
			}
			emit_signal("authentication_expired");
		}
	}
	StoreCall::finish(result, p_call);
}

void PlayFab::cancel_ticket() {
	if (ticket && steam()) {
		steam()->call("cancelAuthTicket", ticket);
	}
	ticket = 0;
	deadline = 0;
}

void PlayFab::reset_session() {
	if (peer) {
		peer->close();
	}
	generation++;
	session = String();
	token = String();
	player_id = String();
	entity_id = String();
	events.clear();
	flush_at = 0;
	cancel_ticket();
	if (login.is_valid()) {
		callable_mp_static(&StoreCall::finish).call_deferred(failure("superseded", "The player changed."), login);
		login.unref();
	}
}

void PlayFab::sign_out() {
	reset_session();
	Purr::get_singleton()->ensure();
	emit_signal("authentication_changed");
}

Signal PlayFab::sign_in_with_steam(bool p_create) {
	if (!is_available() || !steam() || int(Dictionary(steam()->call("get_steam_init_result")).get("status", -1)) != ClassDB::get_integer_constant("Steam", "STEAM_API_INIT_RESULT_OK")) {
		return deferred(failure("unavailable", "Configure PlayFab and initialise Steam first."));
	}
	if (login.is_valid() || is_authenticated()) {
		return deferred(failure("busy", "Sign out before starting another login."));
	}
	const Callable callback = callable_mp(this, &PlayFab::steam_ticket);
	if (!steam()->is_connected("get_ticket_for_web_api", callback)) {
		steam()->connect("get_ticket_for_web_api", callback);
	}
	ticket = steam()->call("getAuthTicketForWebApi", "AzurePlayFab");
	if (!ticket) {
		return deferred(failure("unavailable", "Steam could not issue a ticket."));
	}
	deadline = OS::get_singleton()->get_ticks_msec() + 25000;
	create_account = p_create;
	login.instantiate();
	return Signal(login.ptr(), "completed");
}

void PlayFab::steam_ticket(int64_t p_ticket, int p_result, int p_size, const PackedByteArray &p_data) {
	if (!deadline || ticket != p_ticket) {
		return;
	}
	deadline = 0;
	if (p_result != 1 || p_size <= 0 || p_size > p_data.size()) {
		cancel_ticket();
		Ref<StoreCall> call = login;
		login.unref();
		StoreCall::finish(failure("unavailable", "Steam ticket failed or timed out."), call);
		return;
	}
	credentials(STEAM, String::hex_encode_buffer(p_data.ptr(), p_size), create_account, false);
}

Signal PlayFab::sign_in(Provider p_provider, const String &p_credential, bool p_create) {
	if (login.is_valid() || is_authenticated()) {
		return deferred(failure("busy", "Sign out before starting another login."));
	}
	return credentials(p_provider, p_credential, p_create, false);
}

Signal PlayFab::link_account(Provider p_provider, const String &p_credential) {
	return credentials(p_provider, p_credential, false, true);
}

Signal PlayFab::credentials(Provider p_provider, const String &p_credential, bool p_create, bool p_link) {
	Dictionary body;
	String provider;
	if (p_credential.strip_edges().is_empty()) {
		return deferred(failure("invalid_argument", "Supply a fresh credential."));
	}
	switch (p_provider) {
		case STEAM:
			provider = "Steam";
			body["SteamTicket"] = p_credential;
			body["TicketIsServiceSpecific"] = true;
			break;
		case APPLE:
			provider = "Apple";
			body["IdentityToken"] = p_credential;
			break;
		case GOOGLE_PLAY_GAMES:
			provider = "GooglePlayGamesServices";
			body["ServerAuthCode"] = p_credential;
			break;
		case CUSTOM_ID:
			provider = "CustomID";
			body["CustomId"] = p_credential;
			break;
		default:
			return deferred(failure("invalid_argument", "Unknown provider."));
	}
	if (p_link) {
		body["ForceLink"] = false;
		return post("Client/Link" + provider + (p_provider == CUSTOM_ID || p_provider == APPLE ? "" : "Account"), body, CLIENT);
	}
	body["TitleId"] = title;
	body["CreateAccount"] = p_create;
	if (login.is_null()) {
		login.instantiate();
	}
	post("Client/LoginWith" + provider, body, LOGIN).connect(callable_mp(this, &PlayFab::logged_in).bind(login), CONNECT_ONE_SHOT);
	return Signal(login.ptr(), "completed");
}

void PlayFab::logged_in(const Dictionary &p_result, Ref<StoreCall> p_call) {
	if (login != p_call) {
		return;
	}
	login.unref();
	cancel_ticket();
	if (!bool(p_result.get("ok", false))) {
		StoreCall::finish(p_result, p_call);
		return;
	}
	const Dictionary data = object(p_result, "data");
	const Dictionary auth = object(data, "EntityToken");
	const Dictionary key = object(auth, "Entity");
	if (field(data, "PlayFabId").is_empty() || field(data, "SessionTicket").is_empty() || field(auth, "EntityToken").is_empty() || field(key, "Id").is_empty() || field(key, "Type") != "title_player_account" || (!player_id.is_empty() && (player_id != field(data, "PlayFabId") || entity_id != field(key, "Id")))) {
		StoreCall::finish(failure("invalid_response", "Expected a session for the same title player. Sign out to switch players."), p_call);
		return;
	}
	generation++;
	player_id = data["PlayFabId"];
	entity_id = key["Id"];
	session = data["SessionTicket"];
	token = auth["EntityToken"];
	const uint64_t current = generation;
	Purr::get_singleton()->sync();
	if (current == generation) {
		emit_signal("authentication_changed");
	}
	Dictionary result;
	result["ok"] = true;
	result["player_id"] = player_id;
	result["entity_id"] = entity_id;
	result["newly_created"] = data.get("NewlyCreated", false);
	StoreCall::finish(current == generation ? result : failure("superseded", "The player changed."), p_call);
}

Signal PlayFab::get_title_data(const PackedStringArray &p_keys) {
	Dictionary body;
	if (!p_keys.is_empty()) {
		body["Keys"] = p_keys;
	}
	return post("Client/GetTitleData", body, CLIENT);
}

static Dictionary event_entry(const String &p_name, const Dictionary &p_payload) {
	Dictionary event;
	event["EventNamespace"] = "custom";
	event["Name"] = p_name;
	event["Payload"] = p_payload.duplicate(true);
	return event;
}

Signal PlayFab::write_event(const String &p_name, const Dictionary &p_payload) {
	if (!bool(GLOBAL_GET("playfab/telemetry_enabled"))) {
		return deferred(failure("disabled", "Telemetry is disabled."));
	}
	Array batch;
	batch.push_back(event_entry(p_name, p_payload));
	Dictionary body;
	body["Events"] = batch;
	return post("Event/WriteTelemetryEvents", body, ENTITY);
}

bool PlayFab::queue_event(const String &p_name, const Dictionary &p_payload) {
	if (!is_authenticated() || !bool(GLOBAL_GET("playfab/telemetry_enabled")) || events.size() >= 100 || p_name.is_empty()) {
		return false;
	}
	if (events.is_empty()) {
		flush_at = OS::get_singleton()->get_ticks_msec() + 10000;
	}
	events.push_back(event_entry(p_name, p_payload));
	return true;
}

Signal PlayFab::flush_events() {
	if (!bool(GLOBAL_GET("playfab/telemetry_enabled"))) {
		events.clear();
		return deferred(failure("disabled", "Telemetry is disabled."));
	}
	if (events.is_empty()) {
		Dictionary result;
		result["ok"] = true;
		return deferred(result);
	}
	Dictionary body;
	body["Events"] = events;
	events = Array();
	flush_at = 0;
	return post("Event/WriteTelemetryEvents", body, ENTITY);
}

void PlayFab::flushed(const Dictionary &p_result, uint64_t p_generation) {
	if (generation == p_generation) {
		emit_signal("events_flushed", p_result);
	}
}

void PlayFab::tick() {
	const uint64_t now = OS::get_singleton()->get_ticks_msec();
	if (deadline && now >= deadline) {
		steam_ticket(ticket, 0, 0, PackedByteArray());
	}
	if (!events.is_empty() && !bool(GLOBAL_GET("playfab/telemetry_enabled"))) {
		events.clear();
		flush_at = 0;
	}
	if (!events.is_empty() && (now >= flush_at || events.size() >= CLAMP(int(GLOBAL_GET("playfab/event_batch_size")), 1, 100))) {
		flush_events().connect(callable_mp(this, &PlayFab::flushed).bind(generation), CONNECT_ONE_SHOT);
	}
}

// One versioned object holds the complete set of small saves. Only a
// successful listing may be used as the basis for a conditional write.
Signal PlayFab::list_files() {
	Dictionary body;
	body["EscapeObject"] = false;
	body["Entity"] = entity();
	Ref<StoreCall> call;
	call.instantiate();
	post("Object/GetObjects", body, ENTITY).connect(callable_mp(this, &PlayFab::listed).bind(call), CONNECT_ONE_SHOT);
	return Signal(call.ptr(), "completed");
}

void PlayFab::listed(const Dictionary &p_result, Ref<StoreCall> p_call) {
	if (!bool(p_result.get("ok", false))) {
		StoreCall::finish(p_result, p_call);
		return;
	}
	Dictionary corrupt = failure("corrupt", "Invalid PlayFab save snapshot.");
	const Dictionary data = object(p_result, "data");
	const Dictionary owner = object(data, "Entity");
	if (data.has("Entity") && (field(owner, "Type") != "title_player_account" || field(owner, "Id") != entity_id)) {
		StoreCall::finish(failure("account_changed", "The PlayFab save snapshot belongs to another player."), p_call);
		return;
	}
	const Dictionary objects = object(data, "Objects");
	const Dictionary snapshot = object(object(objects, "PurrSaves"), "DataObject");
	if (data.get("Objects", Variant()).get_type() != Variant::DICTIONARY || data.get("ProfileVersion", Variant()).get_type() != Variant::FLOAT || double(data["ProfileVersion"]) < 0 || double(data["ProfileVersion"]) > INT32_MAX || double(data["ProfileVersion"]) != int64_t(data["ProfileVersion"]) || (objects.has("PurrSaves") && snapshot.is_empty())) {
		StoreCall::finish(corrupt, p_call);
		return;
	}
	Array files;
	for (const KeyValue<Variant, Variant> &item : snapshot) {
		const Dictionary slot = object(snapshot, item.key);
		const String encoded = field(slot, "contents");
		const String revision = field(slot, "revision");
		if (encoded.is_empty() || revision.is_empty() || !String(item.key).begins_with("purr_")) {
			StoreCall::finish(corrupt, p_call);
			return;
		}
		Dictionary entry;
		entry["name"] = item.key;
		entry["metadata"] = slot;
		entry["bytes"] = CoreBind::Marshalls::get_singleton()->base64_to_raw(encoded);
		files.push_back(entry);
	}
	Dictionary result;
	result["ok"] = true;
	result["files"] = files;
	result["snapshot"] = snapshot;
	result["version"] = data["ProfileVersion"];
	StoreCall::finish(result, p_call);
}

Signal PlayFab::upload(const Dictionary &p_snapshot, int64_t p_version) {
	Dictionary save;
	save["ObjectName"] = "PurrSaves";
	save["DataObject"] = p_snapshot;
	Array objects;
	objects.push_back(save);
	Dictionary body;
	body["Entity"] = entity();
	body["ExpectedProfileVersion"] = p_version;
	body["Objects"] = objects;
	Ref<StoreCall> call;
	call.instantiate();
	post("Object/SetObjects", body, ENTITY).connect(callable_mp(this, &PlayFab::uploaded).bind(call), CONNECT_ONE_SHOT);
	return Signal(call.ptr(), "completed");
}

void PlayFab::uploaded(const Dictionary &p_result, Ref<StoreCall> p_call) {
	if (!bool(p_result.get("ok", false))) {
		StoreCall::finish(p_result, p_call);
		return;
	}
	const Variant results = object(p_result, "data").get("SetResults", Variant());
	if (results.get_type() == Variant::ARRAY && Array(results).size() == 1 && Array(results)[0].get_type() == Variant::DICTIONARY) {
		const Dictionary item = Array(results)[0];
		const String operation = field(item, "SetResult");
		if ((!item.has("ObjectName") || field(item, "ObjectName") == "PurrSaves") && (operation == "Created" || operation == "Updated")) {
			StoreCall::finish(p_result, p_call);
			return;
		}
	}
	StoreCall::finish(failure("conflict", "The PlayFab profile changed during sync."), p_call);
}

Signal PlayFab::get_user_data(const Dictionary &p_request) {
	return post("Client/GetUserData", p_request, CLIENT);
}

Signal PlayFab::update_user_data(const Dictionary &p_request) {
	return post("Client/UpdateUserData", p_request, CLIENT);
}

Signal PlayFab::get_friends_list(const Dictionary &p_request) {
	return post("Client/GetFriendsList", p_request, CLIENT);
}

Signal PlayFab::add_friend(const Dictionary &p_request) {
	return post("Client/AddFriend", p_request, CLIENT);
}

Signal PlayFab::remove_friend(const Dictionary &p_request) {
	return post("Client/RemoveFriend", p_request, CLIENT);
}

Signal PlayFab::execute_cloud_script(const Dictionary &p_request) {
	return post("Client/ExecuteCloudScript", p_request, CLIENT);
}

Signal PlayFab::execute_function(const Dictionary &p_request) {
	return post("CloudScript/ExecuteFunction", p_request, ENTITY);
}

Signal PlayFab::get_statistics(const Dictionary &p_request) {
	return post("Statistic/GetStatistics", p_request, ENTITY);
}

Signal PlayFab::update_statistics(const Dictionary &p_request) {
	return post("Statistic/UpdateStatistics", p_request, ENTITY);
}

Signal PlayFab::get_leaderboard(const Dictionary &p_request) {
	return post("Leaderboard/GetLeaderboard", p_request, ENTITY);
}

Signal PlayFab::get_inventory_items(const Dictionary &p_request) {
	return post("Inventory/GetInventoryItems", p_request, ENTITY);
}

Signal PlayFab::search_items(const Dictionary &p_request) {
	return post("Catalog/SearchItems", p_request, ENTITY);
}

Signal PlayFab::purchase_inventory_items(const Dictionary &p_request) {
	return post("Inventory/PurchaseInventoryItems", p_request, ENTITY);
}

Signal PlayFab::subtract_inventory_items(const Dictionary &p_request) {
	return post("Inventory/SubtractInventoryItems", p_request, ENTITY);
}

Signal PlayFab::transfer_inventory_items(const Dictionary &p_request) {
	return post("Inventory/TransferInventoryItems", p_request, ENTITY);
}

Signal PlayFab::create_matchmaking_ticket(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	Dictionary member = object(body, "Creator").duplicate();
	member["Entity"] = entity();
	body["Creator"] = member;
	return post("Match/CreateMatchmakingTicket", body, ENTITY);
}

Signal PlayFab::get_matchmaking_ticket(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	body["EscapeObject"] = false;
	return post("Match/GetMatchmakingTicket", body, ENTITY);
}

Signal PlayFab::cancel_matchmaking_ticket(const Dictionary &p_request) {
	return post("Match/CancelMatchmakingTicket", p_request, ENTITY);
}

Signal PlayFab::join_matchmaking_ticket(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	Dictionary member = object(body, "Member").duplicate();
	member["Entity"] = entity();
	body["Member"] = member;
	return post("Match/JoinMatchmakingTicket", body, ENTITY);
}

Signal PlayFab::get_match(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	body["ReturnMemberAttributes"] = body.get("ReturnMemberAttributes", false);
	body["EscapeObject"] = false;
	return post("Match/GetMatch", body, ENTITY);
}

Signal PlayFab::request_multiplayer_server(const Dictionary &p_request) {
	return post("MultiplayerServer/RequestMultiplayerServer", p_request, ENTITY);
}

Signal PlayFab::create_lobby(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	body["Owner"] = entity();
	body["UseConnections"] = false;
	body["OwnerMigrationPolicy"] = "None";
	body["RestrictInvitesToLobbyOwner"] = body.get("RestrictInvitesToLobbyOwner", true);
	Dictionary member;
	member["MemberEntity"] = entity();
	Array members;
	members.push_back(member);
	body["Members"] = members;
	return post("Lobby/CreateLobby", body, ENTITY);
}

Signal PlayFab::find_lobbies(const Dictionary &p_request) {
	return post("Lobby/FindLobbies", p_request, ENTITY);
}

Signal PlayFab::get_lobby(const Dictionary &p_request) {
	return post("Lobby/GetLobby", p_request, ENTITY);
}

Signal PlayFab::update_lobby(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	body["MemberEntity"] = entity();
	return post("Lobby/UpdateLobby", body, ENTITY);
}

Signal PlayFab::join_lobby(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	body["MemberEntity"] = entity();
	return post("Lobby/JoinLobby", body, ENTITY);
}

Signal PlayFab::leave_lobby(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	body["MemberEntity"] = entity();
	return post("Lobby/LeaveLobby", body, ENTITY);
}

Signal PlayFab::invite_to_lobby(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	body["MemberEntity"] = entity();
	return post("Lobby/InviteToLobby", body, ENTITY);
}

Signal PlayFab::write_events(const Dictionary &p_request) {
	Dictionary body = p_request.duplicate();
	if (!bool(GLOBAL_GET("playfab/telemetry_enabled"))) {
		return deferred(failure("disabled", "Telemetry is disabled."));
	}
	return post("Event/WriteEvents", body, ENTITY);
}

void PlayFab::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &PlayFab::is_available);
	ClassDB::bind_method(D_METHOD("is_authenticated"), &PlayFab::is_authenticated);
	ClassDB::bind_method(D_METHOD("get_player_id"), &PlayFab::get_player_id);
	ClassDB::bind_method(D_METHOD("get_entity_id"), &PlayFab::get_entity_id);
	ClassDB::bind_method(D_METHOD("sign_in", "provider", "credential", "create_account"), &PlayFab::sign_in, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("sign_in_with_steam", "create_account"), &PlayFab::sign_in_with_steam, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("link_account", "provider", "credential"), &PlayFab::link_account);
	ClassDB::bind_method(D_METHOD("sign_out"), &PlayFab::sign_out);
	ClassDB::bind_method(D_METHOD("get_title_data", "keys"), &PlayFab::get_title_data, DEFVAL(PackedStringArray()));
	ClassDB::bind_method(D_METHOD("write_event", "event_name", "payload"), &PlayFab::write_event);
	ClassDB::bind_method(D_METHOD("queue_event", "event_name", "payload"), &PlayFab::queue_event);
	ClassDB::bind_method(D_METHOD("flush_events"), &PlayFab::flush_events);
	ClassDB::bind_method(D_METHOD("get_user_data", "request"), &PlayFab::get_user_data, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("update_user_data", "request"), &PlayFab::update_user_data, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_friends_list", "request"), &PlayFab::get_friends_list, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("add_friend", "request"), &PlayFab::add_friend, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("remove_friend", "request"), &PlayFab::remove_friend, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("execute_cloud_script", "request"), &PlayFab::execute_cloud_script, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("execute_function", "request"), &PlayFab::execute_function, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_statistics", "request"), &PlayFab::get_statistics, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("update_statistics", "request"), &PlayFab::update_statistics, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_leaderboard", "request"), &PlayFab::get_leaderboard, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_inventory_items", "request"), &PlayFab::get_inventory_items, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("search_items", "request"), &PlayFab::search_items, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("purchase_inventory_items", "request"), &PlayFab::purchase_inventory_items, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("subtract_inventory_items", "request"), &PlayFab::subtract_inventory_items, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("transfer_inventory_items", "request"), &PlayFab::transfer_inventory_items, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("create_matchmaking_ticket", "request"), &PlayFab::create_matchmaking_ticket, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_matchmaking_ticket", "request"), &PlayFab::get_matchmaking_ticket, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("cancel_matchmaking_ticket", "request"), &PlayFab::cancel_matchmaking_ticket, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("join_matchmaking_ticket", "request"), &PlayFab::join_matchmaking_ticket, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_match", "request"), &PlayFab::get_match, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("request_multiplayer_server", "request"), &PlayFab::request_multiplayer_server, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("create_lobby", "request"), &PlayFab::create_lobby, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("find_lobbies", "request"), &PlayFab::find_lobbies, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_lobby", "request"), &PlayFab::get_lobby, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("update_lobby", "request"), &PlayFab::update_lobby, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("join_lobby", "request"), &PlayFab::join_lobby, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("leave_lobby", "request"), &PlayFab::leave_lobby, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("invite_to_lobby", "request"), &PlayFab::invite_to_lobby, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("write_events", "request"), &PlayFab::write_events, DEFVAL(Dictionary()));
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "player_id", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", "get_player_id");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "entity_id", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", "get_entity_id");
	ADD_SIGNAL(MethodInfo("authentication_changed"));
	ADD_SIGNAL(MethodInfo("authentication_expired"));
	ADD_SIGNAL(MethodInfo("events_flushed", PropertyInfo(Variant::DICTIONARY, "result")));
	BIND_ENUM_CONSTANT(STEAM);
	BIND_ENUM_CONSTANT(APPLE);
	BIND_ENUM_CONSTANT(GOOGLE_PLAY_GAMES);
	BIND_ENUM_CONSTANT(CUSTOM_ID);
}
