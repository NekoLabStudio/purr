# purr --headless --path samples/android_tv -s test.gd
extends SceneTree

class Delivery:
	extends Object
	signal finished(id: int, result: Dictionary)
	signal progress(state: Dictionary)

	func request(id: int, action: String, value: String) -> void:
		progress.emit({"pack": value, "status": 2})
		finished.emit(id, {"ok": true, "pack": value, "action": action})
		finished.emit(id, {"ok": false, "error": "duplicate"})
		progress.emit({"pack": value, "status": 4})


class Billing:
	extends Object
	var generation: int
	signal state(snapshot: Dictionary)
	signal finished(id: int, result: Dictionary)

	func isAvailable() -> bool:
		return true

	func catalogue(version, _items, _consumables, _subscriptions, _server) -> void:
		generation = version

	func consume(id: int, token: String) -> void:
		finished.emit(id, {"ok": token == "ticket"})
		finished.emit(id, {"ok": false})


var failed := false


func check(ok: bool, label: String) -> void:
	if not ok:
		failed = true
		push_error(label)


func _initialize() -> void:
	run.call_deferred()


func tap(key: Key) -> void:
	for pressed in [true, false]:
		var event := InputEventKey.new()
		event.keycode = key
		event.pressed = pressed
		root.push_input(event)


func run() -> void:
	var missing: Dictionary = await GooglePlay.request_review()
	check(not missing.ok and missing.error == "unavailable", "missing service")
	var delivery := Delivery.new()
	Engine.register_singleton("PlayAssetsAndroid", delivery)
	var events := []
	GooglePlay.pack_changed.connect(func(state): events.append(state.status))
	var pack: Dictionary = await GooglePlay.request_pack("levels")
	await process_frame
	check(pack.ok and pack.action == "fetch" and events == [2, 4], "pack state and duplicate reply")
	Engine.unregister_singleton("PlayAssetsAndroid")
	delivery.free()
	var billing := Billing.new()
	ProjectSettings.set_setting("google_play/billing", true)
	Engine.register_singleton("PurrStoreAndroid", billing)
	GooglePlayStore.load_catalogue(["dlc"], [], [], false)
	billing.state.emit.call_deferred({"catalogue": billing.generation, "status": "ready", "owned": {"dlc": true}})
	GooglePlayStore.load_catalogue(["dlc"], ["coins"], ["plan"], true)
	await process_frame
	check(not GooglePlayStore.are_entitlements_ready() and not GooglePlayStore.owns("dlc"), "ignore old ownership even when product IDs overlap")
	billing.state.emit({"catalogue": billing.generation, "owned": {"dlc": true}, "status": "ready", "transactions": {"ticket": {"products": ["plan"], "pending": true}}})
	check(GooglePlayStore.get_entitlement_state("plan") == "pending", "pending purchase")
	check(GooglePlayStore.get_entitlement_state("dlc") == "owned", "active purchase")
	billing.state.emit({"catalogue": billing.generation, "status": "failed", "owned": {"dlc": true}})
	check(GooglePlayStore.owns("dlc") and not GooglePlayStore.are_entitlements_ready(), "stale cache")
	billing.state.emit({"catalogue": billing.generation, "status": "ready"})
	check(GooglePlayStore.get_entitlement_state("dlc") == "unowned", "revoked purchase")
	var consumed: Dictionary = await GooglePlayStore.consume("ticket")
	check(consumed.ok, "first callback wins")
	Engine.unregister_singleton("PurrStoreAndroid")
	billing.free()
	var menu = load("res://menu.tscn").instantiate()
	root.add_child(menu)
	await process_frame
	check(menu.resume_button.has_focus(), "initial focus")
	await process_frame
	tap(KEY_DOWN)
	var save_button := root.gui_get_focus_owner() as Button
	check(save_button != null and save_button.text == "Save", "remote down moves to Save")
	tap(KEY_UP)
	check(menu.resume_button.has_focus(), "remote up moves to Continue")
	for size in [Vector2i(1280, 720), Vector2i(1920, 1080), Vector2i(3840, 2160)]:
		root.size = size
		await process_frame
		check(menu.get_global_rect().encloses(menu.menu.get_global_rect()), "menu fits at %s" % size)
	var start := InputEventJoypadButton.new()
	start.button_index = JOY_BUTTON_START
	start.pressed = true
	start.device = 2
	menu._input(start)
	menu._input(start)
	check(menu.seats.size() == 1, "one guest per controller")
	var guest = menu.seats[2]
	menu.connection(2, false)
	check(menu.seats.is_empty(), "release disconnected controller")
	start.device = 7
	menu._input(start)
	check(menu.seats[7] == guest, "rejoin the same guest with a different device ID")
	menu.player_name.grab_focus()
	menu.connection(8, true)
	check(menu.player_name.has_focus(), "hotplug preserves keyboard focus")
	menu.player_name.text_submitted.emit("Player")
	check(menu.resume_button.has_focus(), "return from text submission")
	menu.player_name.grab_focus()
	menu.back()
	check(menu.resume_button.has_focus(), "restore focus")
	menu.previous_focus = save_button
	menu.notification(Node.NOTIFICATION_APPLICATION_RESUMED)
	check(save_button != null and save_button.has_focus(), "restore focus after resume")
	var actions = load("res://play.gd").new()
	root.add_child(actions)
	var pc := Delivery.new()
	Engine.register_singleton("PlayInputAndroid", pc)
	var map_result: Dictionary = await actions.publish_controls()
	check(map_result.ok and map_result.action == "map", "publish controls from InputMap")
	var mapping = JSON.parse_string(map_result.pack)
	check(mapping.actions[0].key == 51 and mapping.actions[1].mouse == 10, "keyboard and mouse codes")
	var remaps := []
	GooglePlay.input_map_changed.connect(func(state): remaps.append(state))
	var overlay := {"id": 10, "actions": [{"id": 1, "keys": [19], "mouse": []}]}
	pc.progress.emit(overlay)
	await process_frame
	check(remaps == [overlay], "overlay remaps reach prompts")
	var original := InputMap.action_get_events("accelerate")
	check(original[0].physical_keycode == KEY_W, "overlay keeps gameplay binding")
	InputMap.action_erase_events("accelerate")
	var arrow := InputEventKey.new()
	arrow.keycode = KEY_UP
	InputMap.action_add_event("accelerate", arrow)
	var rebound: Dictionary = await actions.publish_controls()
	var changed = JSON.parse_string(rebound.pack)
	check(changed.actions[0].key == 19 and changed.actions[0].id == mapping.actions[0].id, "stable ID after rebind")
	InputMap.action_erase_events("accelerate")
	for event in original:
		InputMap.action_add_event("accelerate", event)
	Engine.unregister_singleton("PlayInputAndroid")
	pc.free()
	actions.queue_free()
	var packer := PCKPacker.new()
	check(packer.pck_start("user://levels.pck") == OK, "create test pack")
	check(packer.add_file_from_buffer("res://bonus.tscn", preload("res://build_pack.gd").LEVEL.to_utf8_buffer()) == OK, "add bonus scene")
	check(packer.flush() == OK, "write test pack")
	await menu.pack_changed({"pack": "levels", "status": 4, "path": OS.get_user_data_dir()})
	check(menu.status.text == "Bonus level loaded from the asset pack", "mount PCK and load threaded scene")
	menu.queue_free()
	await process_frame
	check(not LocalPlayers.players.has(guest), "release guest on exit")
	print("FAIL Android service tests" if failed else "PASS Android service tests")
	quit(1 if failed else 0)
