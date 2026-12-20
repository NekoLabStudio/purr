# Does not start discovery, change connected hardware or play haptics.
extends SceneTree

func _initialize() -> void:
	if not Engine.has_singleton("GameController") or not Engine.has_singleton("CoreHaptics"):
		quit(1)
		return
	var pads := Engine.get_singleton("GameController")
	var haptics := Engine.get_singleton("CoreHaptics")
	const MISSING := -2
	if not pads.get_info(MISSING).is_empty() or not pads.get_motion(MISSING).is_empty() or not pads.get_inputs(MISSING).is_empty():
		quit(1)
		return
	if pads.get_glyph(MISSING, "test") or pads.set_light(MISSING, Color.WHITE) != ERR_UNAVAILABLE:
		quit(1)
		return
	if haptics.is_available(MISSING) or haptics.stop(MISSING) != ERR_UNAVAILABLE or haptics.seek(-1.0, MISSING) != ERR_INVALID_PARAMETER:
		quit(1)
		return
	for request in [
		["play", [2.0, 0.5, 0.0, MISSING], "invalid_parameter"],
		["play", [0.5, 0.5, 0.0, MISSING], "unavailable"],
		["play_pattern", [{}, MISSING], "invalid_pattern"],
		["play_ahap", ["res://missing.ahap", MISSING], "not_found"],
		["play_ahap", ["res://double_tap.ahap", MISSING], "unavailable"],
	]:
		var result: Dictionary = await haptics.callv(request[0], request[1])
		if result.ok or result.error != request[2] or result.message.is_empty():
			push_error("Unexpected result from %s" % request[0])
			quit(1)
			return
	quit(0)
