# Run by the Android bundle fixture with an extracted install-time split and PCK offset.
extends SceneTree


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 2 or not ProjectSettings.load_resource_pack(args[0], false, int(args[1])):
		push_error("Cannot mount the PCK in its APK")
		quit(1)
		return
	var scene := load("res://bonus.tscn") as PackedScene
	if not scene:
		quit(1)
		return
	var bonus := scene.instantiate() as Label
	var ok := bonus != null and bonus.text == "Bonus level loaded from the asset pack"
	if bonus:
		bonus.free()
	quit(0 if ok else 1)
