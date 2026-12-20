# Run in an unsigned macOS editor. No Apple account or network required.
extends SceneTree

func _initialize() -> void:
	if not Engine.has_singleton("AppleSignIn"):
		quit(1)
		return
	var service := Engine.get_singleton("AppleSignIn")
	if service.is_available() or service.cancel():
		quit(1)
		return
	for request in [
		["authorize", [4], "invalid_scope"],
		["get_credential_state", [""], "invalid_id"],
		["get_credential_state", ["sample"], "unconfigured"],
		["authorize", [], "unconfigured"],
	]:
		var result: Dictionary = await service.callv(request[0], request[1])
		if result.ok or result.error != request[2] or result.message.is_empty():
			push_error("Unexpected result from %s" % request[0])
			quit(1)
			return
	quit(0)
