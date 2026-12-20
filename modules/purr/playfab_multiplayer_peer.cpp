#include "playfab_multiplayer_peer.h"

#include "playfab.h"
#include "platform_sdk.h"

#include "core/io/file_access.h"
#include "core/os/os.h"

void PlayFabMultiplayerPeer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("create_host", "capacity", "voice"), &PlayFabMultiplayerPeer::create_host, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("join", "host_entity_id", "descriptor", "invitation", "voice"), &PlayFabMultiplayerPeer::join, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_peer_id_for_player", "entity_id"), &PlayFabMultiplayerPeer::get_peer_id_for_player);
	ClassDB::bind_method(D_METHOD("send_text", "text"), &PlayFabMultiplayerPeer::send_text);
	ClassDB::bind_method(D_METHOD("set_microphone_muted", "muted"), &PlayFabMultiplayerPeer::set_microphone_muted);
	ADD_SIGNAL(MethodInfo("invitation_ready", PropertyInfo(Variant::STRING, "descriptor"), PropertyInfo(Variant::STRING, "invitation")));
	ADD_SIGNAL(MethodInfo("text_received", PropertyInfo(Variant::STRING, "entity_id"), PropertyInfo(Variant::STRING, "text")));
	ADD_SIGNAL(MethodInfo("audio_failed"));
}

int PlayFabMultiplayerPeer::get_peer_id_for_player(const String &p_user) const {
	if (p_user.is_empty()) {
		return 0;
	}
	return p_user == host ? 1 : int(2 + p_user.hash() % 0x7ffffffd);
}

Error PlayFabMultiplayerPeer::create_host(int p_capacity, bool p_voice) {
	if (p_capacity < 2 || p_capacity > 128) {
		return ERR_INVALID_PARAMETER;
	}
	return start(p_capacity, PlayFab::get_singleton()->get_entity_id(), "", "", p_voice);
}

Error PlayFabMultiplayerPeer::join(const String &p_host, const String &p_descriptor, const String &p_invitation, bool p_voice) {
	if (p_host.is_empty() || p_host == PlayFab::get_singleton()->get_entity_id() || p_descriptor.is_empty() || p_invitation.is_empty()) {
		return ERR_INVALID_PARAMETER;
	}
	return start(0, p_host, p_descriptor, p_invitation, p_voice);
}

Error PlayFabMultiplayerPeer::start(int p_capacity, const String &p_host, const String &p_descriptor, const String &p_invitation, bool p_voice) {
	PlayFab *api = PlayFab::get_singleton();
	if (!api->is_authenticated()) {
		return ERR_UNCONFIGURED;
	}
	if (api->peer) {
		return ERR_ALREADY_IN_USE;
	}
	OS *os = OS::get_singleton();
	if (os->get_name() != "Windows" || sizeof(void *) != 8) {
		return ERR_UNAVAILABLE;
	}
	const String directory = os->get_executable_path().get_base_dir();
	const String path = directory.path_join("purr_party.dll");
#ifdef TOOLS_ENABLED
	const String dependency = PlatformSDK::party_runtime();
	if (dependency.is_empty()) {
		return ERR_UNCONFIGURED;
	}
#else
	const String dependency = directory.path_join("PartyWin.dll");
#endif
	// Load the selected runtime first. In the editor it lives outside the
	// executable directory and Windows resolves adapter imports by name.
	OS::GDExtensionData options;
	options.also_set_library_path = true;
	if (!FileAccess::exists(path) || !FileAccess::exists(dependency) ||
			os->open_dynamic_library(dependency, runtime, &options) != OK ||
			os->open_dynamic_library(path, library, &options) != OK) {
		close();
		return ERR_UNAVAILABLE;
	}
	void *entry = nullptr;
	if (os->get_dynamic_library_symbol_handle(library, "purr_party_v2", entry) == OK) {
		bridge = reinterpret_cast<const PartyBridge *(*)()>(entry)();
	}
	if (bridge) {
		network = bridge->open(api->title.utf8().get_data(), api->entity_id.utf8().get_data(), api->token.utf8().get_data(), p_capacity, p_descriptor.utf8().get_data(), p_invitation.utf8().get_data(), p_voice);
	}
	if (!network) {
		close();
		return ERR_CANT_CONNECT;
	}
	api->peer = this;
	host = p_host;
	local = get_peer_id_for_player(api->entity_id);
	status = CONNECTION_CONNECTING;
	expires = os->get_ticks_msec() + 60000;
	return OK;
}

Error PlayFabMultiplayerPeer::send_text(const String &p_text) {
	if (status != CONNECTION_CONNECTED) {
		return ERR_UNCONFIGURED;
	}
	if (p_text.is_empty() || p_text.utf8().length() > 1023) {
		return ERR_INVALID_PARAMETER;
	}
	return bridge->chat(network, p_text.utf8().get_data()) ? OK : FAILED;
}

Error PlayFabMultiplayerPeer::set_microphone_muted(bool p_muted) {
	if (status != CONNECTION_CONNECTED) {
		return ERR_UNCONFIGURED;
	}
	return bridge->mute(network, p_muted) ? OK : ERR_UNAVAILABLE;
}

// Copy before Party releases the state changes. Only emit signals afterwards,
// so a game may safely sign out or close its peer from a signal handler.
void PlayFabMultiplayerPeer::receive(void *p_context, PartyBridge::Event p_event, const char *p_user, const void *p_bytes, uint32_t p_size) {
	auto *peer = static_cast<PlayFabMultiplayerPeer *>(p_context);
	if (p_size > 16384) {
		return;
	}
	if (peer->changes.size() >= 2048) {
		peer->overflow = true;
		return;
	}
	Event event;
	event.type = p_event;
	if (p_user) {
		event.user = String::utf8(p_user);
	}
	if (p_size) {
		event.bytes.resize(p_size);
		memcpy(event.bytes.ptrw(), p_bytes, p_size);
	}
	peer->changes.push_back(event);
}

void PlayFabMultiplayerPeer::apply(const Event &p_event) {
	const int id = get_peer_id_for_player(p_event.user);
	switch (p_event.type) {
		case PartyBridge::READY:
			ready = true;
			break;
		case PartyBridge::INVITATION:
			emit_signal("invitation_ready", p_event.user, String::utf8((const char *)p_event.bytes.ptr(), p_event.bytes.size()));
			return;
		case PartyBridge::JOIN:
			if (id == local || (players.has(id) && players[id] != p_event.user)) {
				close();
				return;
			}
			if (!id || ignored.has(id) || players.has(id) || is_refusing_new_connections()) {
				return;
			}
			players[id] = p_event.user;
			if (status == CONNECTION_CONNECTED) {
				if (!bridge->allow_chat(network, p_event.user.utf8().get_data(), true)) {
					close();
					return;
				}
				emit_signal("peer_connected", id);
			}
			break;
		case PartyBridge::LEAVE:
			if (players.has(id) && players[id] == p_event.user) {
				disconnect_peer(id, false);
				ignored.erase(id);
			}
			return;
		case PartyBridge::CHAT_JOIN:
			if (status == CONNECTION_CONNECTED && players.has(id) && players[id] == p_event.user &&
					!bridge->allow_chat(network, p_event.user.utf8().get_data(), true)) {
				close();
			}
			return;
		case PartyBridge::TEXT:
			if (players.has(id) && players[id] == p_event.user) {
				emit_signal("text_received", p_event.user, String::utf8((const char *)p_event.bytes.ptr(), p_event.bytes.size()));
			}
			return;
		case PartyBridge::AUDIO_ERROR:
			emit_signal("audio_failed");
			return;
		case PartyBridge::MESSAGE:
			if (players.has(id) && players[id] == p_event.user && p_event.bytes.size() > 2 && p_event.bytes[0] <= TRANSFER_MODE_RELIABLE) {
				if (packets.size() >= 1024) {
					close();
					return;
				}
				packets.push_back(Packet{ p_event.bytes, id });
			}
			return;
	}
	if (ready && status == CONNECTION_CONNECTING && (is_server() || players.has(1))) {
		status = CONNECTION_CONNECTED;
		Vector<int> ids;
		if (!is_server()) {
			ids.push_back(1);
		}
		for (const KeyValue<int, String> &player : players) {
			if (player.key != 1) {
				ids.push_back(player.key);
			}
		}
		for (int peer : ids) {
			if (players.has(peer)) {
				if (!bridge->allow_chat(network, players[peer].utf8().get_data(), true)) {
					close();
					return;
				}
				emit_signal("peer_connected", peer);
			}
		}
	}
}

void PlayFabMultiplayerPeer::poll() {
	if (!network) {
		return;
	}
	if ((status == CONNECTION_CONNECTING && OS::get_singleton()->get_ticks_msec() > expires) || !bridge->poll(network, receive, this) || overflow) {
		close();
		return;
	}
	while (!changes.is_empty()) {
		Event event = changes.front()->get();
		changes.pop_front();
		apply(event);
	}
}

Error PlayFabMultiplayerPeer::get_packet(const uint8_t **r_buffer, int &r_buffer_size) {
	if (packets.is_empty()) {
		return ERR_UNAVAILABLE;
	}
	current = packets.front()->get().bytes;
	packets.pop_front();
	*r_buffer = current.ptr() + 2;
	r_buffer_size = current.size() - 2;
	return OK;
}

Error PlayFabMultiplayerPeer::put_packet(const uint8_t *p_buffer, int p_buffer_size) {
	if (status != CONNECTION_CONNECTED) {
		return ERR_UNCONFIGURED;
	}
	if (p_buffer_size <= 0 || p_buffer_size > get_max_packet_size() || get_transfer_channel() < 0 || get_transfer_channel() > 255) {
		return ERR_INVALID_PARAMETER;
	}
	if (target > 0 && !players.has(target)) {
		return ERR_DOES_NOT_EXIST;
	}
	PackedByteArray bytes;
	bytes.resize(p_buffer_size + 2);
	bytes.set(0, get_transfer_mode());
	bytes.set(1, get_transfer_channel());
	memcpy(bytes.ptrw() + 2, p_buffer, p_buffer_size);
	// Party flags: guaranteed delivery (1) and sequential delivery (2).
	uint32_t flags = get_transfer_mode() == TRANSFER_MODE_RELIABLE ? 3 : get_transfer_mode() == TRANSFER_MODE_UNRELIABLE_ORDERED ? 2
																																 : 0;
	for (const KeyValue<int, String> &player : players) {
		if ((target > 0 && player.key != target) || target == -player.key) {
			continue;
		}
		if (!bridge->send(network, player.value.utf8().get_data(), bytes.ptr(), bytes.size(), flags)) {
			return FAILED;
		}
	}
	return OK;
}

void PlayFabMultiplayerPeer::disconnect_peer(int p_peer, bool p_force) {
	if (!players.has(p_peer)) {
		return;
	}
	const bool announced = status == CONNECTION_CONNECTED;
	const bool revoked = !announced || bridge->allow_chat(network, players[p_peer].utf8().get_data(), false);
	players.erase(p_peer);
	ignored.insert(p_peer);
	for (auto *item = packets.front(); item;) {
		auto *next = item->next();
		if (item->get().sender == p_peer) {
			packets.erase(item);
		}
		item = next;
	}
	if (p_peer == 1 || !revoked) {
		close();
	}
	if (announced && !p_force) {
		emit_signal("peer_disconnected", p_peer);
	}
}

void PlayFabMultiplayerPeer::close() {
	if (network) {
		bridge->close(network);
	}
	if (library) {
		OS::get_singleton()->close_dynamic_library(library);
	}
	if (runtime) {
		OS::get_singleton()->close_dynamic_library(runtime);
		runtime = nullptr;
	}
	PlayFab *api = PlayFab::get_singleton();
	if (api && api->peer == this) {
		api->peer = nullptr;
	}
	bridge = nullptr;
	network = nullptr;
	library = nullptr;
	ready = false;
	overflow = false;
	local = target = 0;
	status = CONNECTION_DISCONNECTED;
	host = String();
	changes.clear();
	packets.clear();
	players.clear();
	ignored.clear();
}
