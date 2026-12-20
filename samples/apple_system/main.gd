extends CenterContainer

var preferences: Object
var device: Object

func _ready() -> void:
	if Engine.has_singleton("AccessibilityPreferences"):
		preferences = Engine.get_singleton("AccessibilityPreferences")
		device = Engine.get_singleton("DeviceStatus")
		preferences.changed.connect(update_menu)
		update_menu()
	$Actions/Save.pressed.connect(apply_settings)
	$Actions/Music.grab_focus.call_deferred()

func update_menu() -> void:
	var values: Dictionary = preferences.get_preferences()
	theme = Theme.new()
	theme.default_font_size = roundi(22.0 * values.get("text_scale", 1.0))
	var colour := Color.WHITE if values.increase_contrast else Color.LIGHT_GRAY
	$Actions/Heading.add_theme_color_override("font_color", colour)

func apply_settings() -> void:
	var token: int = device.begin_interval("Apply sound settings") if device else 0
	AudioServer.set_bus_mute(0, not $Actions/Music.button_pressed)
	var message := "Sound on" if $Actions/Music.button_pressed else "Sound off"
	$Actions/Status.text = message
	if preferences:
		preferences.announce(message)
	if token:
		device.end_interval(token)
