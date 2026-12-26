extends SceneTree

# Run in a disposable copy. Exercise real local writes and reads across
# a backend change without signing in or requesting a network operation.
func _initialize() -> void:
	ProjectSettings.set_setting("saves/backend", "local")
	var slot := "test_device_" + Crypto.new().generate_random_bytes(8).hex_encode()
	assert(not Saves.read_device_slot(slot).found)
	assert(Saves.read_device_slot("../slot").error == "invalid_slot")
	assert(Saves.save(slot, {"coins": 17}))
	var revision: String = Saves.get_slot_info(slot).revision
	ProjectSettings.set_setting("saves/backend", "playfab")
	var player = LocalPlayers.player
	var copy := Saves.read_device_slot(slot)
	assert(copy.ok and copy.found and copy.revision == revision and copy.data.coins == 17)
	assert(LocalPlayers.player == player and not Saves.has(slot))
	ProjectSettings.set_setting("saves/backend", "local")
	assert(Saves.remove(slot))
	assert(Saves.read_device_slot(slot).deleted)
	print("PASS read-only device migration")
	quit()
