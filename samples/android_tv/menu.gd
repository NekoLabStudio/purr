extends CenterContainer

var menu := VBoxContainer.new()
var player_name := LineEdit.new()
var status := Label.new()
var pads := Label.new()
var seats := {}
var disconnected: Array[LocalPlayer] = []
var previous_focus: Control
var loading_bonus := false
var confirming := false
var resume_button: Button
var level := 1


func button(title: String, action: Callable) -> Button:
	var item := Button.new()
	item.text = title
	item.custom_minimum_size = Vector2(480, 56)
	item.pressed.connect(action)
	menu.add_child(item)
	return item


func _ready() -> void:
	add_child(menu)
	menu.add_theme_constant_override("separation", 14)
	var title := Label.new()
	title.text = "Living room"
	title.add_theme_font_size_override("font_size", 40)
	menu.add_child(title)
	player_name.placeholder_text = "Player name"
	player_name.max_length = 24
	player_name.text_submitted.connect(func(_text): resume_button.grab_focus())
	menu.add_child(player_name)
	resume_button = button("Continue", advance)
	button("Save", save_game)
	button("Check Play services", check_play)
	if ProjectSettings.get_setting("google_play/assets", false):
		GooglePlay.pack_changed.connect(pack_changed)
		button("Download bonus level", download)
	button("Exit", leave)
	menu.add_child(pads)
	menu.add_child(status)
	if Saves.has("progress"):
		var saved: Dictionary = Saves.load("progress")
		player_name.text = saved.name
		level = saved.level
	LocalPlayers.player_changed.connect(reset_players)
	Input.joy_connection_changed.connect(connection)
	resume_button.grab_focus()
	refresh()
	var info: Dictionary = await GooglePlay.get_device_info()
	status.text = ("TV %s   •   Store %s" % [info.tv, info.play_store]) if info.ok else "Local play"


func refresh() -> void:
	resume_button.text = "Continue level %d" % level
	pads.text = "%d players   •   Press Start to join" % (1 + seats.size())


func advance() -> void:
	level += 1
	save_game()
	refresh()


func save_game() -> void:
	status.text = "Saved" if Saves.save("progress", {"level": level, "name": player_name.text}) else "Save failed"


func check_play() -> void:
	if not PlayGames.is_available():
		status.text = "Play Games unavailable   •   Local play remains available"
		return
	var login: Dictionary = await PlayGames.authenticate()
	status.text = login.player_name if login.ok else login.error
	resume_button.grab_focus()


func reset_players() -> void:
	seats.clear()
	disconnected.clear()
	refresh()


func _exit_tree() -> void:
	for guest in seats.values() + disconnected:
		LocalPlayers.remove_guest(guest)


func connection(device: int, connected: bool) -> void:
	if not connected and seats.has(device):
		disconnected.append(seats[device])
		seats.erase(device)
		status.text = "Controller disconnected   •   Press Start to rejoin"
	refresh()
	if not get_viewport().gui_get_focus_owner():
		resume_button.grab_focus()


func _input(event: InputEvent) -> void:
	if event is InputEventJoypadButton and event.pressed and event.button_index == JOY_BUTTON_START:
		if not seats.has(event.device) and seats.size() < 3:
			# Android may assign a new device ID. Start reclaims the oldest vacant seat.
			var guest: LocalPlayer = LocalPlayers.add_guest() if disconnected.is_empty() else disconnected.pop_front()
			if guest:
				seats[event.device] = guest
				status.text = "Controller joined"
				refresh()
		get_viewport().set_input_as_handled()


func back() -> void:
	if player_name.has_focus():
		DisplayServer.virtual_keyboard_hide()
		resume_button.grab_focus()
	else:
		leave()


func leave() -> void:
	save_game()
	get_tree().quit()


func _unhandled_input(event: InputEvent) -> void:
	if event.is_action_pressed("ui_cancel"):
		back()


func _notification(what: int) -> void:
	if not is_node_ready():
		return
	match what:
		NOTIFICATION_WM_GO_BACK_REQUEST:
			back()
		NOTIFICATION_APPLICATION_PAUSED:
			previous_focus = get_viewport().gui_get_focus_owner()
			save_game()
		NOTIFICATION_APPLICATION_RESUMED:
			if is_instance_valid(previous_focus) and previous_focus.is_visible_in_tree():
				previous_focus.grab_focus()
			else:
				resume_button.grab_focus()


func download() -> void:
	var state: Dictionary = await GooglePlay.get_pack_state("levels")
	if not state.ok:
		status.text = state.error
		return
	if state.status in [0, 8, 5, 6]:
		state = await GooglePlay.request_pack("levels")
		if not state.ok:
			status.text = state.error
			return
	pack_changed(state)


func pack_changed(state: Dictionary) -> void:
	if state.pack != "levels":
		return
	match state.status:
		4:
			if loading_bonus:
				return
			if not ResourceLoader.exists("res://bonus.tscn"):
				var path: String = state.get("file", "")
				if path.is_empty() and not state.get("path", "").is_empty():
					path = state.path.path_join("levels.pck")
					if not FileAccess.file_exists(path):
						path = state.path.path_join("textures/levels.pck")
				if path.is_empty() or not ProjectSettings.load_resource_pack(path, false, state.get("offset", 0)):
					status.text = "Cannot mount the bonus level"
					return
			if ResourceLoader.load_threaded_request("res://bonus.tscn") != OK:
				status.text = "Cannot load the bonus level"
				return
			loading_bonus = true
			while ResourceLoader.load_threaded_get_status("res://bonus.tscn") == ResourceLoader.THREAD_LOAD_IN_PROGRESS:
				await get_tree().process_frame
			var level_scene := ResourceLoader.load_threaded_get("res://bonus.tscn") as PackedScene
			loading_bonus = false
			if level_scene:
				var bonus := level_scene.instantiate() as Label
				status.text = bonus.text
				bonus.free()
			else:
				status.text = "Cannot load the bonus level"
		5, 6:
			status.text = "Download stopped   •   Retry with the download button"
		7, 9:
			if confirming:
				return
			confirming = true
			var answer: Dictionary = await GooglePlay.confirm_download()
			confirming = false
			if not answer.get("accepted", false):
				status.text = "Download postponed"
		_:
			status.text = "Download %d / %d bytes" % [state.downloaded, state.total]
