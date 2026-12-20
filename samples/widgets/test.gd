extends SceneTree

func _initialize() -> void:
	check.call_deferred()

func check() -> void:
	var card := {"title":"Start", "link":"game://start"}
	if GameWidgets.is_available() or GameWidgets.are_activities_enabled() or not GameWidgets.get_activities().is_empty():
		quit(1)
		return
	if GameWidgets.publish([card, card]) != ERR_INVALID_PARAMETER or GameWidgets.publish([card]) != ERR_UNAVAILABLE:
		quit(1)
		return
	if not AppLinks.get_group_directory("group.missing").is_empty() or AppLinks.begin_handoff("missing", "Start", card.link) != ERR_UNCONFIGURED:
		quit(1)
		return
	var start: Dictionary = await GameWidgets.start_activity("Start", "Test", 0, card.link)
	var update: Dictionary = await GameWidgets.update_activity("", "Test", 1)
	if start.ok or start.error != "unavailable" or update.ok or update.error != "invalid_argument":
		quit(1)
		return
	print("PASS widget configuration, callback delivery and Handoff validation")
	quit()
