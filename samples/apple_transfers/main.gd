extends VBoxContainer

var service := Engine.get_singleton("BackgroundTransfers") if Engine.has_singleton("BackgroundTransfers") else null

func _ready() -> void:
	if not service or not service.is_available():
		$Download.disabled = true
		$Refresh.disabled = true
		return
	service.completed.connect(_completed)
	$Download.pressed.connect(_download)
	$Refresh.pressed.connect(_refresh)
	$URL.grab_focus()
	_refresh()

func _download() -> void:
	var result: Dictionary = service.download($URL.text, false)
	$Status.text = "Queued" if result.ok else result.error

func _completed(result: Dictionary) -> void:
	if not result.persisted:
		$Status.text = "Receipt could not be saved"
	elif result.ok:
		$Status.text = "Transfer complete"
	else:
		$Status.text = result.error

func _refresh() -> void:
	var active: Dictionary = await service.get_active()
	var history: Dictionary = await service.get_completed()
	if not active.ok or not history.ok:
		$Status.text = "Could not check transfers"
		return
	var failures := 0
	for receipt in history.transfers:
		if not receipt.ok:
			failures += 1
	$Status.text = "%d active • %d completed • %d failed" % [active.tasks.size(), history.transfers.size() - failures, failures]

func _notification(what: int) -> void:
	if what == NOTIFICATION_APPLICATION_FOCUS_IN and is_node_ready() and service and service.is_available():
		_refresh()
