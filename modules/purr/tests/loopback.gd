extends SceneTree

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	if OS.get_environment("TEST_EOS_VERSION") in ["0.0.0.1", "invalid"]:
		assert(not EpicOnlineServices.is_available())
		print("EOS loopback passed")
		quit()
		return
	assert(EpicOnlineServices.is_available())
	var login: Dictionary = await EpicOnlineServices.authenticate(EpicOnlineServices.STEAM_SESSION_TICKET, "test")
	assert(login.ok and login.product_user_id == "local")
	var refresh: Dictionary = await EpicOnlineServices.authenticate(EpicOnlineServices.STEAM_SESSION_TICKET, "renewed")
	assert(refresh.ok)
	var search: Dictionary = await EpicOnlineServices.find_lobbies()
	assert(search.ok and search.lobby_ids == PackedStringArray(["open"]))
	var lobby: Dictionary = await EpicOnlineServices.create_lobby(2)
	assert(lobby.ok and lobby.lobby_id == "test")
	var peer := EOSMultiplayerPeer.new()
	assert(peer.create() == OK and peer.get_unique_id() == 1)
	peer.poll()
	var data := PackedByteArray()
	data.resize(65536)
	for i in data.size():
		data[i] = i % 253
	peer.transfer_channel = 2
	assert(peer.put_packet(data) == OK)
	peer.poll()
	assert(peer.get_available_packet_count() == 1)
	assert(peer.get_packet_peer() == peer.get_peer_id_for_player("remote"))
	assert(peer.get_packet_channel() == 2 and peer.get_packet() == data)
	peer.transfer_channel = 3
	assert(peer.put_packet(data) == OK)
	peer.poll()
	assert(peer.get_available_packet_count() == 0)
	peer.transfer_mode = MultiplayerPeer.TRANSFER_MODE_UNRELIABLE_ORDERED
	assert(peer.put_packet(PackedByteArray([1])) == OK)
	assert(peer.put_packet(PackedByteArray([2])) == OK)
	peer.poll()
	assert(peer.get_available_packet_count() == 1 and peer.get_packet() == PackedByteArray([2]))
	assert(peer.put_packet(PackedByteArray([3])) == OK)
	peer.poll()
	assert(peer.get_available_packet_count() == 1)
	peer.disconnect_peer(peer.get_peer_id_for_player("remote"))
	assert(peer.get_available_packet_count() == 0)
	peer.close()
	print("EOS loopback passed")
	quit()
