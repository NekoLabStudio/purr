extends Label

func _ready() -> void:
	if not Engine.has_singleton("AppLinks"):
		text = "App links are unavailable."
		return
	Engine.get_singleton("AppLinks").links_available.connect(_open_links)
	_open_links()

func _open_links() -> void:
	for url in Engine.get_singleton("AppLinks").take_pending():
		if url == "examplegame://menu/help":
			text = "Help"
