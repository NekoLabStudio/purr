# purr --headless --path samples/apple_system -s test.gd
extends SceneTree

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	if not Engine.has_singleton("AccessibilityPreferences"):
		print("SKIP Apple-only settings")
		quit()
		return
	var preferences := Engine.get_singleton("AccessibilityPreferences")
	var values: Dictionary = preferences.get_preferences()
	for key in ["voice_over", "switch_control", "reduce_motion", "increase_contrast", "reduce_transparency", "differentiate_without_color"]:
		if typeof(values.get(key)) != TYPE_BOOL:
			quit(1)
			return
	values.clear()
	if preferences.get_preferences().is_empty() or preferences.announce(" ") != ERR_INVALID_PARAMETER:
		quit(1)
		return
	var device := Engine.get_singleton("DeviceStatus")
	if device.supports_reports() and device.set_reports_enabled(false) != OK:
		quit(1)
		return
	if device.end_interval(0) or device.begin_interval("") != 0:
		quit(1)
		return
	var token: int = device.begin_interval("Sample")
	if token and (not device.end_interval(token) or device.end_interval(token)):
		quit(1)
		return
	var battery: Dictionary = device.get_battery()
	if battery.ok:
		if battery.level < 0 or battery.level > 1 or typeof(battery.charging) != TYPE_BOOL:
			quit(1)
			return
	elif not battery.has_all(["error", "message"]):
		quit(1)
		return
	var menu: Control = load("res://main.tscn").instantiate()
	root.add_child(menu)
	await process_frame
	if not menu.get_node("Actions/Music").has_focus():
		quit(1)
		return
	print("PASS accessibility snapshot, focus, battery and signpost lifecycle")
	quit()
