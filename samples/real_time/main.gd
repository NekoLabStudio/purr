extends VBoxContainer

var peer := GameCenterMultiplayerPeer.new()
var searching := false

func _ready() -> void:
	GameCenter.match_invite_accepted.connect(_accept)
	GameCenter.authentication_changed.connect(_identity)
	peer.match_started.connect(_started)
	peer.match_failed.connect(_failed)
	peer.player_disconnected.connect(func(_id): _leave())
	$Find.pressed.connect(func(): _request(peer.find_match(2, 2)))
	$Invite.pressed.connect(func(): _request(peer.show_matchmaker(2, 2)))
	$Wave.pressed.connect(func(): wave.rpc())
	$Leave.pressed.connect(_leave)
	_refresh("Signing in…")
	var login: Dictionary = await GameCenter.authenticate()
	if not login.ok:
		_refresh(login.message)
	elif not searching and not peer.has_match():
		_refresh("Ready")

func _identity() -> void:
	if not GameCenter.is_authenticated():
		_leave()

func _accept(_sender: String) -> void:
	if not searching and not peer.has_match():
		_request(peer.accept_invite())

func _request(error: Error) -> void:
	searching = error == OK
	_refresh("Connecting…" if searching else error_string(error))

func _failed(_code: String, message: String) -> void:
	searching = false
	_refresh(message)

func _started() -> void:
	searching = false
	var ids := peer.get_player_ids()
	ids.append(peer.get_local_player_id())
	ids.sort()
	peer.set_host(ids[0])
	multiplayer.multiplayer_peer = peer
	_refresh("Connected")

@rpc("any_peer", "call_remote", "reliable")
func wave() -> void:
	$Status.text = "Your opponent waved."

func _leave() -> void:
	multiplayer.multiplayer_peer = OfflineMultiplayerPeer.new()
	if searching:
		peer.cancel_matchmaking()
	searching = false
	peer.close()
	_refresh("Match closed")

func _refresh(message: String) -> void:
	$Status.text = message
	$Find.disabled = searching or peer.has_match() or not GameCenter.is_authenticated() or GameCenter.is_multiplayer_restricted()
	$Invite.disabled = $Find.disabled
	$Wave.disabled = not peer.has_match()
	$Leave.disabled = not searching and not peer.has_match()
	for button in [$Find, $Wave, $Leave]:
		if not button.disabled:
			button.grab_focus()
			break
