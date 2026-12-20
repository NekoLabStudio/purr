# purr --headless --path samples/app_links -s test.gd --uri=examplegame://menu/help --uri=examplegame://menu/start
extends SceneTree

func _initialize() -> void:
	var links := Engine.get_singleton("AppLinks")
	var expected := PackedStringArray(["examplegame://menu/help", "examplegame://menu/start"])
	if not links or links.take_pending() != expected or not links.take_pending().is_empty():
		push_error("Expected both launch URLs exactly once.")
		quit(1)
		return
	quit()
