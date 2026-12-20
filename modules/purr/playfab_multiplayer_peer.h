#pragma once

#include "party/bridge.h"

#include "scene/main/multiplayer_peer.h"

class PlayFabMultiplayerPeer : public MultiplayerPeer {
	GDCLASS(PlayFabMultiplayerPeer, MultiplayerPeer);
	struct Packet {
		PackedByteArray bytes;
		int sender;
	};
	struct Event {
		PartyBridge::Event type;
		String user;
		PackedByteArray bytes;
	};
	List<Event> changes;
	List<Packet> packets;
	PackedByteArray current;
	HashMap<int, String> players;
	HashSet<int> ignored;
	String host;
	int local = 0;
	int target = 0;
	bool ready = false;
	bool overflow = false;
	uint64_t expires = 0;
	ConnectionStatus status = CONNECTION_DISCONNECTED;
	void *runtime = nullptr;
	void *library = nullptr;
	const PartyBridge *bridge = nullptr;
	void *network = nullptr;
	static void receive(void *p_context, PartyBridge::Event p_event, const char *p_user, const void *p_bytes, uint32_t p_size);
	Error start(int p_capacity, const String &p_host, const String &p_descriptor, const String &p_invitation, bool p_voice);
	void apply(const Event &p_event);

protected:
	static void _bind_methods();

public:
	Error create_host(int p_capacity, bool p_voice);
	Error join(const String &p_host, const String &p_descriptor, const String &p_invitation, bool p_voice);
	Error send_text(const String &p_text);
	Error set_microphone_muted(bool p_muted);
	int get_peer_id_for_player(const String &p_user) const;
	int get_available_packet_count() const override { return packets.size(); }
	Error get_packet(const uint8_t **r_buffer, int &r_buffer_size) override;
	Error put_packet(const uint8_t *p_buffer, int p_buffer_size) override;
	int get_max_packet_size() const override { return 16382; }
	void set_target_peer(int p_target) override { target = p_target; }
	int get_packet_peer() const override { return packets.is_empty() ? 0 : packets.front()->get().sender; }
	TransferMode get_packet_mode() const override { return packets.is_empty() ? TRANSFER_MODE_RELIABLE : TransferMode(packets.front()->get().bytes[0]); }
	int get_packet_channel() const override { return packets.is_empty() ? 0 : packets.front()->get().bytes[1]; }
	void disconnect_peer(int p_peer, bool p_force = false) override;
	bool is_server() const override { return local == 1; }
	void poll() override;
	void close() override;
	int get_unique_id() const override { return local; }
	ConnectionStatus get_connection_status() const override { return status; }
	~PlayFabMultiplayerPeer() { close(); }
};
