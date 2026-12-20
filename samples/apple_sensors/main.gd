extends VBoxContainer

var location := Engine.get_singleton("CoreLocation") if Engine.has_singleton("CoreLocation") else null
var health := Engine.get_singleton("HealthKit") if Engine.has_singleton("HealthKit") else null

func _ready() -> void:
	$Health.disabled = not health or not health.is_available()
	$Health.pressed.connect(_steps)
	$Consent.pressed.connect(_request_access)
	$Location.pressed.connect(_accuracy)
	if location:
		location.authorization_changed.connect(_refresh)
	_refresh()
	for button in [$Consent, $Location, $Health]:
		if not button.disabled:
			button.grab_focus()
			break

func _refresh() -> void:
	$Consent.disabled = true
	$Location.disabled = true
	if location and location.is_available():
		var status: int = location.get_authorization()
		$Consent.disabled = status != location.AUTHORIZATION_UNDETERMINED
		$Location.disabled = status not in [location.AUTHORIZATION_WHEN_IN_USE, location.AUTHORIZATION_ALWAYS]
		if $Consent.disabled and $Location.disabled:
			$Status.text = "Location denied or restricted."
		elif not $Location.disabled:
			$Status.text = "Location authorised."
			$Location.grab_focus()
		else:
			$Status.text = "Location access has not been requested."

func _request_access() -> void:
	var error: int = location.request_authorization()
	if error != OK:
		$Status.text = error_string(error)

func _accuracy() -> void:
	var result: Dictionary = await location.request_location()
	$Status.text = "Accuracy ±%.0f m" % result.accuracy if result.ok else result.error

func _steps() -> void:
	$Health.disabled = true
	var access: Dictionary = await health.request_authorization(health.STEPS)
	if access.ok:
		var now := Time.get_unix_time_from_system()
		var result: Dictionary = await health.get_total(health.STEPS, now - 3600.0, now)
		$Status.text = "%.0f steps in the last hour" % result.value if result.ok else result.error
	else:
		$Status.text = access.error
	$Health.disabled = false
