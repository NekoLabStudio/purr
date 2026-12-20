extends VBoxContainer

const ID := "reminder"

func _ready() -> void:
	if not Engine.has_singleton("Notifications") or not Notifications.is_available():
		$Status.text = "Enable notifications in an Apple export."
		$Schedule.disabled = true
		$Cancel.disabled = true
		return
	Notifications.events_available.connect(_receive)
	$Schedule.pressed.connect(_schedule)
	$Cancel.pressed.connect(_cancel)
	$Schedule.grab_focus()
	_receive()

func _receive() -> void:
	for event in Notifications.take_events():
		if event.get("notification", {}).get("id", "") == ID:
			$Status.text = "Reminder received."

func _schedule() -> void:
	$Schedule.disabled = true
	var result: Dictionary = await Notifications.request_permission()
	if result.ok:
		var content := {"badge": 1}
		if Notifications.supports_alerts():
			content["body"] = "Your reminder is here."
		result = await Notifications.schedule(ID, content, {"seconds": 60})
	$Status.text = "Reminder scheduled." if result.ok else result.message
	$Schedule.disabled = false

func _cancel() -> void:
	var error := Notifications.cancel([ID])
	$Status.text = "Cancellation requested." if error == OK else error_string(error)
