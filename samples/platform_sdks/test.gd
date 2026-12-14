# purr --headless --path samples/platform_sdks -s test.gd
extends SceneTree

func _initialize() -> void:
	create_timer(10.0).timeout.connect(func(): quit(1))
	run.call_deferred()

func run() -> void:
	assert(not EpicOnlineServices.is_available())
	assert(EpicOnlineServices.get_product_user_id().is_empty())
	assert(EOSMultiplayerPeer.new().create() == ERR_UNCONFIGURED)
	var result: Dictionary = await EpicOnlineServices.authenticate(EpicOnlineServices.DEVICE_ID, "", "Player")
	assert(not result.ok and result.error == "unavailable" and not result.message.is_empty())
	result = await EpicOnlineServices.create_lobby(1)
	assert(not result.ok and result.error == "invalid_capacity")
	if Engine.has_singleton("Steam") and OS.get_environment("STEAMWORKS_SDK_PATH").is_empty():
		var steam := Engine.get_singleton("Steam")
		var init: Dictionary = steam.call("steamInitEx", 0, false)
		assert(init.status != 0 and init.verbal.contains("runtime missing"))
	print("Optional SDK checks passed")
	quit()
