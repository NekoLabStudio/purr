# purr --headless --path samples/android_tv -s build_pack.gd
extends SceneTree

const LEVEL := """[gd_scene format=3]

[node name="Bonus" type="Label"]
text = "Bonus level loaded from the asset pack"
"""


func _initialize() -> void:
	var pack := PCKPacker.new()
	var args := OS.get_cmdline_user_args()
	var suffix := ""
	if not args.is_empty() and args[0] in ["astc", "etc2", "s3tc"]:
		suffix = "." + args[0]
	var error := pack.pck_start("res://levels%s.pck" % suffix)
	if error == OK and not suffix.is_empty():
		error = pack.add_file_from_buffer("res://texture_format.txt", suffix.to_utf8_buffer())
	if error == OK:
		error = pack.add_file_from_buffer("res://bonus.tscn", LEVEL.to_utf8_buffer())
	if error == OK:
		error = pack.flush()
	if error != OK:
		push_error(error_string(error))
	quit(0 if error == OK else 1)
