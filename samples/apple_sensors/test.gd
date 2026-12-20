# Run from the unmodified project with both services disabled.
extends SceneTree

func _initialize() -> void:
	if not Engine.has_singleton("CoreLocation") or not Engine.has_singleton("HealthKit"):
		quit(1)
		return
	var location := Engine.get_singleton("CoreLocation")
	var health := Engine.get_singleton("HealthKit")
	if location.is_available() or health.is_available():
		push_error("Use the sample's default disabled settings.")
		quit(1)
		return
	if location.get_authorization() != location.AUTHORIZATION_UNAVAILABLE or location.request_authorization() != ERR_UNCONFIGURED:
		quit(1)
		return
	var result: Dictionary = await location.request_location()
	if result.ok or result.error != "unconfigured":
		quit(1)
		return
	if health.get_write_status(health.STEPS) != health.WRITE_UNAVAILABLE:
		quit(1)
		return
	for request in [
		["request_authorization", [health.STEPS]],
		["get_samples", [health.WORKOUTS, 0.0, 1.0]],
		["get_total", [health.ACTIVE_ENERGY, 0.0, 1.0]],
	]:
		result = await health.callv(request[0], request[1])
		if result.ok or result.error not in ["unsupported", "unconfigured"]:
			push_error("Unexpected result from %s" % request[0])
			quit(1)
			return
	quit(0)
