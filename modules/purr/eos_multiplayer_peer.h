#pragma once

#include "epic_online_services.h"

class EOSMultiplayerPeer : public MultiplayerPeer {
	GDCLASS(EOSMultiplayerPeer, MultiplayerPeer);
	friend struct EOSRuntime;

	struct Packet {
		PackedByteArray data;
		int from;
		int channel;
		TransferMode mode;
	};
	struct Pending {
		Packet packet;
		uint64_t expires;
		uint64_t received = 0;
	};
	HashMap<String, Pending> fragments;
	HashMap<String, uint32_t> latest;
	List<Packet> packets;
	Packet current;
	HashMap<int, String> players;
	HashSet<int> ignored;
	String lobby;
	String host;
	int local_id = 0;
	int target = 0;
	uint32_t sequence = 0;
	bool connected = false;
	void receive(int p_from, int p_channel, const uint8_t *p_data, int p_size);
	void update_members();
	void remove_player(int p_peer);

protected:
	static void _bind_methods();

public:
	Error create();
	int get_peer_id_for_player(const String &p_user) const;
	int get_available_packet_count() const override { return packets.size(); }
	Error get_packet(const uint8_t **r_buffer, int &r_buffer_size) override;
	Error put_packet(const uint8_t *p_buffer, int p_buffer_size) override;
	int get_max_packet_size() const override { return 65536; }
	void set_target_peer(int p_peer_id) override { target = p_peer_id; }
	int get_packet_peer() const override { return packets.is_empty() ? 0 : packets.front()->get().from; }
	TransferMode get_packet_mode() const override { return packets.is_empty() ? TRANSFER_MODE_RELIABLE : packets.front()->get().mode; }
	int get_packet_channel() const override { return packets.is_empty() ? 0 : packets.front()->get().channel; }
	void disconnect_peer(int p_peer, bool p_force = false) override;
	bool is_server() const override { return local_id == 1; }
	void poll() override;
	void close() override;
	int get_unique_id() const override { return local_id; }
	ConnectionStatus get_connection_status() const override { return connected ? CONNECTION_CONNECTED : CONNECTION_DISCONNECTED; }
	~EOSMultiplayerPeer() { close(); }
};
