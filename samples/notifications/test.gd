# Run in an editor without notification capabilities.
extends SceneTree

func _initialize() -> void:
	check.call_deferred()

func check() -> void:
	var grant: Dictionary = await BackgroundTasks.schedule("org.example.refresh")
	if grant.ok or grant.error != "unsupported" or BackgroundTasks.is_available() or not BackgroundTasks.get_running().is_empty():
		quit(1)
		return
	if BackgroundTasks.cancel("org.example.refresh") != ERR_UNAVAILABLE or BackgroundTasks.complete("missing", true) != ERR_UNAVAILABLE:
		quit(1)
		return
	if Notifications.is_available() or Notifications.register_remote() != ERR_UNCONFIGURED:
		quit(1)
		return
	var replies := []
	for call in [Notifications.get_settings(), Notifications.request_permission(), Notifications.get_pending()]:
		call.connect(func(reply: Dictionary): replies.append(reply))
	await process_frame
	await process_frame
	if replies.size() != 3 or not Notifications.take_events().is_empty():
		quit(1)
		return
	for reply in replies:
		if reply.ok or reply.error != "unconfigured":
			quit(1)
			return
	for trigger in [{"seconds": -1}, {"seconds": 59, "repeat": true}, {"calendar": {"hour": 25}}, {"calendar": {}}, {"unexpected": true}]:
		var invalid: Dictionary = await Notifications.schedule("test", {"body": "test"}, trigger)
		if invalid.ok or invalid.error != "invalid_argument":
			quit(1)
			return
	var interval: Dictionary = await Notifications.schedule("test", {"body": "test"}, {"seconds": 60, "repeat": true})
	var daily: Dictionary = await Notifications.schedule("test", {"badge": 1}, {"calendar": {"hour": 9}, "repeat": true})
	if interval.error != "unconfigured" or daily.error != "unconfigured":
		quit(1)
		return
	print("PASS notification validation and unavailable callbacks")
	quit()
