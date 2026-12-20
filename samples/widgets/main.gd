extends VBoxContainer

const ROUTE := "https://example.org/expedition"
const CARDS := [
	{"title": "Expedition", "detail": "Ready to depart", "link": ROUTE},
	{"title": "Camp", "detail": "Two visitors", "link": "https://example.org/camp"}
]
var activity := ""
var progress := 0.0

func _ready() -> void:
	$Publish.disabled = not GameWidgets.is_available()
	$Activity.disabled = not GameWidgets.are_activities_enabled()
	$Publish.pressed.connect(_publish)
	$Activity.pressed.connect(_advance)
	$Publish.grab_focus()
	AppLinks.links_available.connect(_route)
	_route()
	for item in GameWidgets.get_activities():
		if item.link == ROUTE:
			activity = item.id
			progress = item.progress
			break

func _route() -> void:
	for link in AppLinks.take_pending():
		for card in CARDS:
			if link == card.link:
				$Message.text = card.title

func _publish() -> void:
	var result := GameWidgets.publish(CARDS)
	$Message.text = "Refresh requested" if result == OK else error_string(result)

func _advance() -> void:
	$Activity.disabled = true
	var result: Dictionary
	if activity.is_empty():
		result = await GameWidgets.start_activity("Expedition", "Departing", 0.0, ROUTE)
		if result.ok:
			activity = result.id
			progress = 0.0
	else:
		var next := minf(progress + 0.5, 1.0)
		result = await GameWidgets.update_activity(activity, "Arrived" if next == 1.0 else "Halfway", next, next == 1.0)
		if result.ok:
			progress = next
			if next == 1.0:
				activity = ""
	$Message.text = str(progress * 100) + "%" if result.ok else result.message
	$Activity.disabled = not GameWidgets.are_activities_enabled()
