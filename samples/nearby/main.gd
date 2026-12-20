extends VBoxContainer
## One host and one guest on a trusted LAN. No Internet service is involved.

const GAME := "local_game_v1"
const PORT := 24761

var name_input := LineEdit.new()
var hosts := OptionButton.new()
var status := Label.new()
var invite_box := ConfirmationDialog.new()
var ticket := PackedByteArray()
var expires := 0
var hosting := false
var peer: ENetMultiplayerPeer
var api: SceneMultiplayer


func _ready() -> void:
	api = multiplayer as SceneMultiplayer
	api.auth_callback = authenticate_peer
	api.peer_authenticating.connect(send_ticket)
	api.peer_connected.connect(func(_id: int): status.text = "Connected. Send a greeting.")
	api.peer_disconnected.connect(func(_id: int): stop("Peer disconnected."))
	api.connection_failed.connect(func(): stop("Connection failed."))
	api.server_disconnected.connect(func(): stop("Host disconnected."))
	add_child(status)
	name_input.text = "Guest %d" % randi_range(100, 999)
	name_input.max_length = 20
	add_child(name_input)
	button("Host", host_game)
	button("Find local games", browse)
	add_child(hosts)
	button("Ask to join", request_join)
	button("Send a greeting", greet)
	button("Stop", stop)
	add_child(invite_box)
	invite_box.confirmed.connect(answer.bind(true))
	invite_box.canceled.connect(answer.bind(false))
	Nearby.started.connect(func(): status.text = "Ready for local play.")
	Nearby.hosts_changed.connect(refresh)
	Nearby.invitation_received.connect(receive)
	Nearby.invitation_accepted.connect(connect_game)
	Nearby.failed.connect(func(error: Dictionary): stop(error.message))
	status.text = "Choose a nickname." if Nearby.is_configured() else "Export a signed Apple build for discovery."
	name_input.grab_focus()


func button(title: String, callback: Callable) -> void:
	var control := Button.new()
	control.text = title
	control.pressed.connect(callback)
	add_child(control)


func stop(message := "Stopped.") -> void:
	Nearby.stop()
	invite_box.hide()
	ticket = PackedByteArray()
	expires = 0
	hosts.clear()
	if peer != null:
		api.multiplayer_peer = OfflineMultiplayerPeer.new()
		peer.close()
		peer = null
	status.text = message


func check(error: Error) -> void:
	if error != OK:
		stop(error_string(error))


func host_game() -> void:
	stop("Starting local game…")
	hosting = true
	check(Nearby.start_advertising(GAME, name_input.text, PORT))


func browse() -> void:
	stop("Looking for games…")
	hosting = false
	check(Nearby.start_browsing(GAME))


func refresh() -> void:
	hosts.clear()
	for label in Nearby.get_hosts():
		hosts.add_item(label)


func request_join() -> void:
	if hosts.selected >= 0:
		status.text = "Waiting for host approval…"
		check(Nearby.invite(hosts.get_item_text(hosts.selected), name_input.text))


func receive(nickname: String) -> void:
	invite_box.dialog_text = "Allow %s to join?" % nickname
	invite_box.popup_centered()


func answer(accept: bool) -> void:
	if accept:
		peer = ENetMultiplayerPeer.new()
		var error := peer.create_server(PORT, 1)
		if error != OK:
			stop(error_string(error))
			return
		api.multiplayer_peer = peer
	check(Nearby.respond(accept))


func connect_game(session: Dictionary) -> void:
	Nearby.stop()
	ticket = session.ticket
	expires = Time.get_ticks_msec() + 15000
	status.text = "Connecting…"
	if not hosting:
		peer = ENetMultiplayerPeer.new()
		var error := peer.create_client(session.address, session.port)
		if error != OK:
			stop(error_string(error))
			return
		api.multiplayer_peer = peer


func send_ticket(id: int) -> void:
	if not hosting and id == 1 and ticket.size() == 16:
		if api.send_auth(id, ticket) == OK:
			ticket = PackedByteArray()
			api.complete_auth(id)


func authenticate_peer(id: int, data: PackedByteArray) -> void:
	if hosting and ticket.size() == 16 and data == ticket and Time.get_ticks_msec() < expires:
		ticket = PackedByteArray()
		api.complete_auth(id)
	else:
		api.disconnect_peer(id)


func _process(_delta: float) -> void:
	if expires and Time.get_ticks_msec() >= expires:
		expires = 0
		if api.get_peers().is_empty():
			stop("Invitation expired.")


func greet() -> void:
	if peer != null and not api.get_peers().is_empty():
		greeting.rpc()


@rpc("any_peer", "call_remote", "reliable")
func greeting() -> void:
	status.text = "Hello from the other device!"


func _exit_tree() -> void:
	Nearby.stop()
	if peer:
		peer.close()
