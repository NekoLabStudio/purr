extends VBoxContainer

var identity: LineEdit
var lobby: LineEdit
var target: LineEdit
var status := Label.new()
var invitation := ""
var lobby_host := ""
var peer: EOSMultiplayerPeer

func _ready() -> void:
	add_child(status)
	if not EpicOnlineServices.is_available():
		status.text = "Set the EOS SDK path in Editor Settings and the product and client in Project Settings."
		return
	identity = LineEdit.new()
	lobby = LineEdit.new()
	target = LineEdit.new()
	status.text = "Sign in on two devices with the same deployment."
	identity.placeholder_text = "Your Product User ID"
	lobby.placeholder_text = "Current lobby ID"
	for field in [identity, lobby]:
		field.editable = false
		add_child(field)
	target.placeholder_text = "Paste a lobby ID to join or a Product User ID to invite"
	add_child(target)
	button("Sign in with this device", sign_in.bind(true))
	button("Create public lobby", create_lobby)
	button("Join first available public lobby", find_match)
	button("Join by lobby ID", join.bind(""))
	button("Invite by Product User ID", invite)
	button("Accept last invite", accept)
	button("Send a greeting", greet)
	button("Leave lobby", leave)
	EpicOnlineServices.authentication_expiring.connect(sign_in.bind(false))
	EpicOnlineServices.signed_out.connect(signed_out)
	EpicOnlineServices.invite_received.connect(received)
	EpicOnlineServices.lobby_changed.connect(sync_peer)

func button(title: String, action: Callable) -> void:
	var control := Button.new()
	control.text = title
	control.pressed.connect(action)
	add_child(control)

func report(result: Dictionary) -> bool:
	status.text = "Ready" if result.ok else result.message
	return result.ok

func sign_in(create: bool) -> void:
	if report(await EpicOnlineServices.authenticate(EpicOnlineServices.DEVICE_ID, "", "Player", create)):
		identity.text = EpicOnlineServices.get_product_user_id()

func signed_out() -> void:
	identity.clear()
	status.text = "Signed out"

func create_lobby() -> void:
	report(await EpicOnlineServices.create_lobby(4, true))

func find_match() -> void:
	var result: Dictionary = await EpicOnlineServices.find_lobbies()
	if report(result):
		if result.lobby_ids.is_empty():
			status.text = "No open lobbies"
		else:
			join(result.lobby_ids[0])

func join(id: String) -> void:
	report(await EpicOnlineServices.join_lobby(target.text.strip_edges() if id.is_empty() else id))

func invite() -> void:
	report(await EpicOnlineServices.invite_player(target.text.strip_edges()))

func received(id: String, sender: String) -> void:
	invitation = id
	status.text = "Invite from " + sender

func accept() -> void:
	if report(await EpicOnlineServices.accept_invite(invitation)):
		invitation = ""

func leave() -> void:
	report(await EpicOnlineServices.leave_lobby())

func sync_peer() -> void:
	lobby.text = EpicOnlineServices.get_lobby_id()
	var current := EpicOnlineServices.get_lobby_owner()
	if current == lobby_host:
		return
	lobby_host = current
	if peer:
		multiplayer.multiplayer_peer = OfflineMultiplayerPeer.new()
		peer.close()
		peer = null
	if not lobby_host.is_empty():
		peer = EOSMultiplayerPeer.new()
		var error := peer.create()
		if error != OK:
			status.text = error_string(error)
			peer = null
			lobby_host = ""
			return
		multiplayer.multiplayer_peer = peer

func greet() -> void:
	if peer:
		greeting.rpc()

@rpc("any_peer", "call_remote", "reliable")
func greeting() -> void:
	status.text = "Hello from peer %d" % multiplayer.get_remote_sender_id()
