extends SceneTree


func _initialize() -> void:
	Nearby.stop()
	if Nearby.is_ready() or not Nearby.get_hosts().is_empty() or Nearby.respond(true) != ERR_DOES_NOT_EXIST:
		push_error("Unexpected pending invitation.")
		quit(1)
		return
	if Nearby.start_browsing("bad id") != ERR_INVALID_PARAMETER or Nearby.start_advertising("game", "", 1234) != ERR_INVALID_PARAMETER:
		push_error("Invalid Bonjour input was accepted.")
		quit(1)
		return
	if not Nearby.is_configured() and Nearby.start_browsing("game") != ERR_UNCONFIGURED:
		push_error("Started a browser without a local network usage description.")
		quit(1)
		return
	quit()
