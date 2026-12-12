extends Node3D
# Starts OpenXR the usual way. VR is off until the player turns it on (VR.enabled, from the next
# start) or the launch asks for it: run with -openxr to play in a headset. On a Mac, Purr's
# runtime supports a wired PS VR2, Steam Link on the same network or a Vision Pro. Run
# with -- --test to check without a headset: it prints the VR state and what the left controller
# reports (a headset, or a test playing the streamer's part, supplies it), and quits after a few
# seconds.

var stats := Label.new()
var frames := 0
var check_controllers := false

func _ready():
	var overlay := CanvasLayer.new()
	add_child(overlay)
	overlay.add_child(stats)
	stats.position = Vector2(16, 16)
	stats.visible = OS.get_cmdline_user_args().has("--stats")
	var xr := XRServer.find_interface("OpenXR")
	if xr and xr.is_initialized():
		get_viewport().use_xr = true
	check_controllers = OS.get_cmdline_user_args().has("--controllers")
	if check_controllers:
		for hand: XRController3D in [$XROrigin3D/LeftHand, $XROrigin3D/RightHand]:
			hand.button_pressed.connect(_pressed.bind(hand))
	var test := OS.get_cmdline_user_args().has("--test")
	print("check: VR available %s, can choose %s, enabled %s, running %s" % [VR.is_available(), VR.can_choose(), VR.enabled, VR.is_running()])
	if test:
		await get_tree().create_timer(float(OS.get_environment("VR_SAMPLE_SECONDS")) if OS.has_environment("VR_SAMPLE_SECONDS") else 6.0).timeout
		print("check: streaming ", VR.get_streaming_stats())
		print("check: %d frames drawn" % frames)
		var left: XRController3D = $XROrigin3D/LeftHand
		print("check: left controller %s, trigger %.2f, at %s" % ["tracked" if left.get_has_tracking_data() else "not tracked", left.get_float("trigger"), left.position.snapped(Vector3(0.01, 0.01, 0.01))])
		get_tree().quit()

func _unhandled_key_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_F8:
		stats.visible = not stats.visible

func _process(_delta):
	frames += 1
	if stats.visible and frames % 15 == 1:
		var data := VR.get_streaming_stats()
		data.erase("eye_gaze")
		stats.text = JSON.stringify(data, "  ")
	if check_controllers and frames % 30 == 0:
		for hand: XRController3D in [$XROrigin3D/LeftHand, $XROrigin3D/RightHand]:
			print("%s tracked %s, rotation %s, stick %s, trigger %.2f, grip %.2f" % [
				hand.name, hand.get_has_tracking_data(), hand.rotation_degrees.round(),
				hand.get_vector2("primary"), hand.get_float("trigger"), hand.get_float("grip")])

func _pressed(action: String, hand: XRController3D) -> void:
	print("%s pressed %s" % [hand.name, action])
	if action == "ax_button":
		hand.trigger_haptic_pulse("haptic", 0.0, 0.3, 0.1, 0.0)
