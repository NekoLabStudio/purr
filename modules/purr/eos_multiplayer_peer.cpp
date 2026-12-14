#include "eos_multiplayer_peer.h"
#include "eos_runtime.h"
#include "core/io/marshalls.h"
#include "core/os/os.h"

void EOSMultiplayerPeer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("create"), &EOSMultiplayerPeer::create);
	ClassDB::bind_method(D_METHOD("get_peer_id_for_player", "product_user_id"), &EOSMultiplayerPeer::get_peer_id_for_player);
}

namespace {
// Transfer mode, sequence, original length and fragment index. EOS carries the channel.
constexpr int HEADER = 10;
constexpr int PAYLOAD = 1160;
#ifdef PURR_EOS_ENABLED
static_assert(HEADER + PAYLOAD <= EOS_P2P_MAX_PACKET_SIZE);
#endif
} // namespace

int EOSMultiplayerPeer::get_peer_id_for_player(const String &p_user) const {
	if (p_user.is_empty()) {
		return 0;
	}
	return p_user == host ? 1 : int(2 + p_user.hash() % 0x7ffffffd);
}

Error EOSMultiplayerPeer::create() {
	EpicOnlineServices *api = EpicOnlineServices::get_singleton();
	if (!api || !api->is_available() || api->lobby.is_empty() || api->owner.is_empty()) {
		return ERR_UNCONFIGURED;
	}
	if (api->peer) {
		return ERR_ALREADY_IN_USE;
	}
	api->peer = this;
	lobby = api->lobby;
	host = api->owner;
	local_id = get_peer_id_for_player(api->user);
	connected = true;
	return OK;
}

void EOSMultiplayerPeer::update_members() {
	EpicOnlineServices *api = EpicOnlineServices::get_singleton();
	if (api->lobby != lobby || host != api->owner || !api->members.has(api->user)) {
		close();
		return;
	}
	const PackedStringArray members = api->members;
	Vector<int> departed;
	for (const KeyValue<int, String> &entry : players) {
		if (!members.has(entry.value)) {
			departed.push_back(entry.key);
		}
	}
	for (int remote : departed) {
		remove_player(remote);
		emit_signal("peer_disconnected", remote);
		if (!connected) {
			return;
		}
	}
	for (const String &member : members) {
		if (member == api->user) {
			continue;
		}
		const int remote = get_peer_id_for_player(member);
		if (remote == local_id || (players.has(remote) && players[remote] != member)) {
			close();
			return;
		}
		if (ignored.has(remote) || players.has(remote) || is_refusing_new_connections()) {
			continue;
		}
#ifdef PURR_EOS_ENABLED
		EOSRuntime *rt = api->runtime;
		EOS_P2P_AcceptConnectionOptions options = {};
		options.ApiVersion = EOS_P2P_ACCEPTCONNECTION_API_LATEST;
		options.SocketId = &rt->socket;
		options.LocalUserId = rt->local;
		options.RemoteUserId = rt->ProductUserId_FromString(member.utf8().get_data());
		if (rt->P2P_AcceptConnection(rt->p2p, &options) != EOS_EResult::EOS_Success) {
			continue;
		}
#endif
		players[remote] = member;
		emit_signal("peer_connected", remote);
		if (!connected) {
			return;
		}
	}
}

void EOSMultiplayerPeer::poll() {
	if (!connected) {
		return;
	}
	update_members();
	if (!connected) {
		return;
	}
	const uint64_t now = OS::get_singleton()->get_ticks_msec();
	Vector<String> expired;
	for (const KeyValue<String, Pending> &entry : fragments) {
		if (entry.value.expires <= now) {
			expired.push_back(entry.key);
		}
	}
	for (const String &key : expired) {
		fragments.erase(key);
	}
#ifdef PURR_EOS_ENABLED
	EOSRuntime *rt = EpicOnlineServices::get_singleton()->runtime;
	EOS_P2P_ReceivePacketOptions options = {};
	options.ApiVersion = EOS_P2P_RECEIVEPACKET_API_LATEST;
	options.LocalUserId = rt->local;
	options.MaxDataSizeBytes = EOS_P2P_MAX_PACKET_SIZE;
	for (int i = 0; i < 512 && packets.size() < 512; i++) {
		EOS_ProductUserId sender = nullptr;
		EOS_P2P_SocketId socket = {};
		uint8_t channel = 0;
		uint32_t size = 0;
		uint8_t bytes[EOS_P2P_MAX_PACKET_SIZE];
		if (rt->P2P_ReceivePacket(rt->p2p, &options, &sender, &socket, &channel, bytes, &size) != EOS_EResult::EOS_Success) {
			break;
		}
		const String member = rt->id(sender);
		const int remote = get_peer_id_for_player(member);
		if (players.has(remote) && players[remote] == member && !strcmp(socket.SocketName, rt->socket.SocketName)) {
			receive(remote, channel, bytes, size);
		}
	}
#endif
}

Error EOSMultiplayerPeer::put_packet(const uint8_t *p_buffer, int p_size) {
#ifndef PURR_EOS_ENABLED
	return ERR_UNAVAILABLE;
#else
	if (!connected) {
		return ERR_UNCONFIGURED;
	}
	if (p_size <= 0 || p_size > get_max_packet_size() || get_transfer_channel() < 0 || get_transfer_channel() > 255) {
		return ERR_INVALID_PARAMETER;
	}
	if (target > 0 && !players.has(target)) {
		return ERR_DOES_NOT_EXIST;
	}
	EOSRuntime *rt = EpicOnlineServices::get_singleton()->runtime;
	uint8_t bytes[HEADER + PAYLOAD];
	bytes[0] = get_transfer_mode();
	encode_uint32(++sequence, &bytes[1]);
	encode_uint32(p_size, &bytes[5]);
	EOS_P2P_SendPacketOptions send = {};
	send.ApiVersion = EOS_P2P_SENDPACKET_API_LATEST;
	send.LocalUserId = rt->local;
	send.SocketId = &rt->socket;
	send.Channel = get_transfer_channel();
	send.Data = bytes;
	send.bAllowDelayedDelivery = EOS_TRUE;
	send.Reliability = get_transfer_mode() == TRANSFER_MODE_RELIABLE ? EOS_EPacketReliability::EOS_PR_ReliableOrdered : EOS_EPacketReliability::EOS_PR_UnreliableUnordered;
	for (const KeyValue<int, String> &entry : players) {
		if ((target > 0 && target != entry.key) || target == -entry.key) {
			continue;
		}
		send.RemoteUserId = rt->ProductUserId_FromString(entry.value.utf8().get_data());
		for (int offset = 0; offset < p_size; offset += PAYLOAD) {
			bytes[9] = offset / PAYLOAD;
			const int length = MIN(PAYLOAD, p_size - offset);
			memcpy(bytes + HEADER, p_buffer + offset, length);
			send.DataLengthBytes = HEADER + length;
			if (rt->P2P_SendPacket(rt->p2p, &send) != EOS_EResult::EOS_Success) {
				return FAILED;
			}
		}
	}
	return OK;
#endif
}

void EOSMultiplayerPeer::receive(int p_from, int p_channel, const uint8_t *p_data, int p_size) {
	if (p_size <= HEADER || p_data[0] > TRANSFER_MODE_RELIABLE) {
		return;
	}
	const TransferMode mode = TransferMode(p_data[0]);
	const uint32_t seq = decode_uint32(p_data + 1);
	const int total = int(decode_uint32(p_data + 5));
	const int index = p_data[9];
	const int offset = index * PAYLOAD;
	if (total <= offset || total > get_max_packet_size() || p_size != HEADER + MIN(PAYLOAD, total - offset)) {
		return;
	}
	const String channel = itos(p_from) + "/" + itos(p_channel);
	if (mode == TRANSFER_MODE_UNRELIABLE_ORDERED && latest.has(channel) && int32_t(seq - latest[channel]) <= 0) {
		return;
	}
	const String key = channel + "/" + itos(seq);
	if (!fragments.has(key)) {
		if (fragments.size() >= 128) {
			return;
		}
		Pending &part = fragments[key];
		part.packet = { PackedByteArray(), p_from, p_channel, mode };
		part.packet.data.resize(total);
		part.expires = OS::get_singleton()->get_ticks_msec() + 10000;
	}
	Pending &part = fragments[key];
	const uint64_t bit = uint64_t(1) << index;
	if (part.packet.data.size() != total || part.packet.mode != mode || (part.received & bit)) {
		return;
	}
	memcpy(part.packet.data.ptrw() + offset, p_data + HEADER, p_size - HEADER);
	part.received |= bit;
	const int count = (total + PAYLOAD - 1) / PAYLOAD;
	if (part.received == (uint64_t(1) << count) - 1) {
		if (mode == TRANSFER_MODE_UNRELIABLE_ORDERED) {
			latest[channel] = seq;
		}
		packets.push_back(part.packet);
		fragments.erase(key);
	}
}

Error EOSMultiplayerPeer::get_packet(const uint8_t **r_buffer, int &r_size) {
	if (packets.is_empty()) {
		return ERR_UNAVAILABLE;
	}
	current = packets.front()->get();
	packets.pop_front();
	*r_buffer = current.data.ptr();
	r_size = current.data.size();
	return OK;
}

void EOSMultiplayerPeer::remove_player(int p_peer) {
#ifdef PURR_EOS_ENABLED
	EOSRuntime *rt = EpicOnlineServices::get_singleton()->runtime;
	EOS_P2P_CloseConnectionOptions options = {};
	options.ApiVersion = EOS_P2P_CLOSECONNECTION_API_LATEST;
	options.LocalUserId = rt->local;
	options.RemoteUserId = rt->ProductUserId_FromString(players[p_peer].utf8().get_data());
	options.SocketId = &rt->socket;
	rt->P2P_CloseConnection(rt->p2p, &options);
#endif
	players.erase(p_peer);
	// Keep in-flight messages from the remaining members intact.
	const String prefix = itos(p_peer) + "/";
	Vector<String> stale;
	for (const KeyValue<String, Pending> &entry : fragments) {
		if (entry.value.packet.from == p_peer) {
			stale.push_back(entry.key);
		}
	}
	for (const String &key : stale) {
		fragments.erase(key);
	}
	for (int channel = 0; channel <= 255; channel++) {
		latest.erase(prefix + itos(channel));
	}
	for (List<Packet>::Element *item = packets.front(); item;) {
		List<Packet>::Element *next = item->next();
		if (item->get().from == p_peer) {
			packets.erase(item);
		}
		item = next;
	}
}

void EOSMultiplayerPeer::disconnect_peer(int p_peer, bool p_force) {
	if (players.has(p_peer)) {
		remove_player(p_peer);
		ignored.insert(p_peer);
		if (!p_force) {
			emit_signal("peer_disconnected", p_peer);
		}
	}
}

void EOSMultiplayerPeer::close() {
	if (!connected) {
		return;
	}
	connected = false;
	EpicOnlineServices *api = EpicOnlineServices::get_singleton();
	api->peer = nullptr;
#ifdef PURR_EOS_ENABLED
	EOSRuntime *rt = api->runtime;
	EOS_P2P_CloseConnectionsOptions options = {};
	options.ApiVersion = EOS_P2P_CLOSECONNECTIONS_API_LATEST;
	options.LocalUserId = rt->local;
	options.SocketId = &rt->socket;
	rt->P2P_CloseConnections(rt->p2p, &options);
#endif
	players.clear();
	ignored.clear();
	packets.clear();
	fragments.clear();
	latest.clear();
	host = String();
	lobby = String();
	local_id = 0;
	target = 0;
}
