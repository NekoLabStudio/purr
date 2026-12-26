extends SceneTree

func _initialize() -> void:
	var lobby := preload("browser_lobby.gd").new()
	assert(not lobby.local_ipv4("172.32.0.1"))
	assert(lobby.local_ipv4("172.31.1.2"))
	assert(lobby.start("0.0.0.0", 0, "page") == ERR_INVALID_PARAMETER)
	assert(lobby.start("127.0.0.1", 0, "page") == OK)
	var first := lobby.url()
	assert(preload("qr.gd").encode(first).get_size() == Vector2i(37, 37))
	assert(preload("qr.gd").encode("x".repeat(54)) == null)
	lobby.stop()
	assert(lobby.url().is_empty())
	assert(lobby.start("127.0.0.1", 0, "page") == OK)
	assert(first != lobby.url())
	lobby.stop()
	print("PASS browser lobby")
	quit()
