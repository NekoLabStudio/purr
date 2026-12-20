extends VBoxContainer

const SLOT := "campaign"

func _ready() -> void:
	Saves.sync_finished.connect(func(_ok): _refresh())
	Saves.conflict.connect(_choose)
	LocalPlayers.player_changed.connect(_refresh)
	$Advance.pressed.connect(_advance)
	$Sync.pressed.connect(Saves.sync)
	$Local.pressed.connect(_resolve.bind(true))
	$Cloud.pressed.connect(_resolve.bind(false))
	_refresh()
	Saves.sync()

func _level() -> int:
	return int(Saves.load(SLOT)) if Saves.has(SLOT) else 0

func _advance() -> void:
	var next := _level() + 1
	if Saves.save(SLOT, next, {"level": next}):
		_refresh()
	else:
		$Status.text = "Save failed. Check local storage."

func _refresh() -> void:
	var slot := Saves.get_slot_info(SLOT)
	var state := Saves.get_sync_status()
	$Local.visible = slot.conflict
	$Cloud.visible = slot.conflict
	$Advance.disabled = slot.corrupt or slot.conflict or (not state.ready and not Saves.has(SLOT))
	if slot.conflict:
		return
	if slot.corrupt:
		$Status.text = "Local save is damaged. Try restoring from the cloud."
	elif $Advance.disabled:
		$Status.text = "Waiting for a complete restore. " + state.error
	else:
		$Status.text = "Level %d" % _level()
		if slot.pending:
			$Status.text += " • Saved locally, upload pending"
		if not state.error.is_empty():
			$Status.text += " • " + state.error
	if not get_viewport().gui_get_focus_owner():
		($Sync if $Advance.disabled else $Advance).grab_focus()

func _choose(slot: String, local: Dictionary, remote: Dictionary) -> void:
	if slot == SLOT:
		_refresh()
		$Status.text = "Choose the version to keep."
		$Local.text = "This device • level %d" % local.get("level", 0)
		$Cloud.text = "Other device • level %d" % remote.get("level", 0)
		$Local.grab_focus()

func _resolve(keep: bool) -> void:
	Saves.resolve_conflict(SLOT, keep)
	_refresh()
