extends VBoxContainer

var pads := Engine.get_singleton("GameController") if Engine.has_singleton("GameController") else null
var haptics := Engine.get_singleton("CoreHaptics") if Engine.has_singleton("CoreHaptics") else null
var device := -1

func _ready() -> void:
	if not pads or not haptics:
		$Status.text = "Run on an Apple platform."
		$Pulse.disabled = true
		$Pattern.disabled = true
		$Discovery.disabled = true
		return
	pads.controller_connected.connect(_reload)
	pads.controller_disconnected.connect(_reload)
	pads.mappings_changed.connect(_reload)
	pads.discovery_finished.connect(_discovery_finished)
	haptics.finished.connect(_finished)
	$Device.item_selected.connect(_selected)
	$Pulse.pressed.connect(_play.bind(false))
	$Pattern.pressed.connect(_play.bind(true))
	$Discovery.pressed.connect(_discover)
	_reload()
	$Device.grab_focus()

func _reload(_changed_id := -1) -> void:
	$Device.clear()
	$Device.add_item("Built-in device", 0)
	var index := 0
	for id in pads.get_controllers():
		var info: Dictionary = pads.get_info(id)
		$Device.add_item("%s (%d)" % [info.category, id], id)
		if device == id:
			index = $Device.item_count - 1
	$Device.select(index)
	_selected(index)

func _selected(index: int) -> void:
	device = -1 if index == 0 else $Device.get_item_id(index)
	var available: bool = haptics.is_available(device)
	$Pulse.disabled = not available
	$Pattern.disabled = not available
	$Glyph.texture = null
	$Profile.text = "Haptics supported" if available else "No haptics"
	if device == -1:
		return
	var info: Dictionary = pads.get_info(device)
	$Profile.text += " • %s" % info.vendor
	var elements: Dictionary = pads.get_elements(device)
	for key in elements:
		if not elements[key].symbol.is_empty():
			var image: Image = pads.get_glyph(device, key, 64)
			if image:
				$Glyph.texture = ImageTexture.create_from_image(image)
				break

func _play(pattern: bool) -> void:
	var result: Dictionary
	if pattern:
		result = await haptics.play_ahap("res://double_tap.ahap", device)
	else:
		result = await haptics.play(0.4, 0.5, 0.0, device)
	$Status.text = "Playing" if result.ok else result.message

func _finished(id: int, result: Dictionary) -> void:
	if device == id:
		$Status.text = "Finished" if result.ok else result.error

func _discover() -> void:
	var status: int = pads.start_discovery()
	$Status.text = "Searching…" if status == OK else error_string(status)

func _discovery_finished() -> void:
	$Status.text = "Search complete"

func _exit_tree() -> void:
	if pads:
		pads.stop_discovery()
	if haptics:
		haptics.stop(device)
