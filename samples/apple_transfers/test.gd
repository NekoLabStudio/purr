# Editor-only checks. No transfer leaves the device.
extends SceneTree

func _initialize() -> void:
	if not Engine.has_singleton("BackgroundTransfers"):
		quit(1)
		return
	var service := Engine.get_singleton("BackgroundTransfers")
	if service.is_available():
		quit(1)
		return
	for url in ["", "http://example.invalid", "https://name@example.invalid", "file:///tmp", "https://example.invalid/#fragment"]:
		var reply: Dictionary = service.download(url)
		if reply.ok or reply.error != "invalid_url":
			quit(1)
			return
	if service.upload("https://example.invalid", "").error != "invalid_path" or service.acknowledge("../other") != ERR_INVALID_PARAMETER:
		quit(1)
		return
	var result: Dictionary = await service.cancel("bad-id")
	if result.ok or result.error != "invalid_id":
		quit(1)
		return
	result = await service.get_completed()
	if result.ok or result.error != "unavailable":
		quit(1)
		return
	quit(0)
