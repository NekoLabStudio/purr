extends SceneTree
## No entitlement or FaceTime interaction required.


func _initialize() -> void:
	checks.call_deferred()


func checks() -> void:
	SharePlay.stop()
	if SharePlay.is_eligible() or not SharePlay.get_session().is_empty():
		push_error("Unexpected group session.")
		quit(1)
		return
	if SharePlay.join() != ERR_UNAVAILABLE or SharePlay.leave() != ERR_UNAVAILABLE:
		push_error("Inactive session should reject join and leave.")
		quit(1)
		return
	var activated: Dictionary = await SharePlay.activate("counter", "Counter")
	var sent: Dictionary = await SharePlay.send_message(PackedByteArray([1]))
	for reply in [activated, sent]:
		if reply.ok or reply.error != "unavailable" or reply.message.is_empty():
			push_error("Inactive session must return structured errors.")
			quit(1)
			return
	quit()
