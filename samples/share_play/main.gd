extends VBoxContainer
## Each participant owns their counter and sends an updated value when someone joins.

const ACTIVITY := "counter"
var status := Label.new()
var scores := Label.new()
var share := Button.new()
var join := Button.new()
var increase := Button.new()
var leave := Button.new()
var counts := {}


func _ready() -> void:
	add_child(status)
	add_child(scores)
	add_button(share, "Share counter", activate)
	add_button(join, "Join counter", func(): check(SharePlay.join()))
	add_button(increase, "Add one", add_one)
	add_button(leave, "Leave", func(): check(SharePlay.leave()))
	SharePlay.eligibility_changed.connect(func(_eligible: bool): update_buttons())
	SharePlay.session_available.connect(update_buttons)
	SharePlay.session_joined.connect(joined)
	SharePlay.participants_changed.connect(participants_changed)
	SharePlay.message_received.connect(receive)
	SharePlay.session_ended.connect(ended)
	var error := SharePlay.start()
	update_buttons()
	if error != OK:
		status.text = "SharePlay unavailable. Run a signed build with Group Activities enabled."


func add_button(button: Button, title: String, callback: Callable) -> void:
	button.text = title
	button.pressed.connect(callback)
	add_child(button)


func check(error: Error) -> void:
	if error != OK:
		status.text = error_string(error)


func update_buttons() -> void:
	var session := SharePlay.get_session()
	var active := bool(session.get("joined", false))
	share.disabled = not SharePlay.is_eligible() or not session.is_empty()
	join.disabled = active or session.get("activity", "") != ACTIVITY
	increase.disabled = not active
	leave.disabled = session.is_empty()
	status.text = "Start a FaceTime call." if share.disabled else "Ready to share."
	if not session.is_empty():
		status.text = "Sharing the counter." if active else "An activity is available."
	for button in [increase, join, share, leave]:
		if not button.disabled:
			button.grab_focus()
			break


func activate() -> void:
	share.disabled = true
	var answer: Dictionary = await SharePlay.activate(ACTIVITY, "Shared counter")
	update_buttons()
	if not answer.ok:
		status.text = answer.message


func joined() -> void:
	update_buttons()
	participants_changed(SharePlay.get_session().participants)


func participants_changed(players: PackedStringArray) -> void:
	var session := SharePlay.get_session()
	if not session.get("joined", false):
		return
	for id in counts.keys():
		if id not in players:
			counts.erase(id)
	counts.get_or_add(session.local, 0)
	broadcast()


func add_one() -> void:
	var session := SharePlay.get_session()
	if session.get("joined", false):
		counts[session.local] = mini(255, counts.get(session.local, 0) + 1)
		broadcast()


func broadcast() -> void:
	show_total()
	var session := SharePlay.get_session()
	var answer: Dictionary = await SharePlay.send_message(PackedByteArray([counts[session.local]]))
	if not answer.ok:
		status.text = answer.message


func receive(participant: String, data: PackedByteArray) -> void:
	if data.size() == 1 and participant in SharePlay.get_session().get("participants", []):
		counts[participant] = data[0]
		show_total()


func show_total() -> void:
	var total := 0
	for count in counts.values():
		total += count
	scores.text = "Total across active participants: %d" % total


func ended(_id: String, reason: String) -> void:
	counts.clear()
	show_total()
	update_buttons()
	if not reason.is_empty():
		status.text = reason


func _exit_tree() -> void:
	SharePlay.stop()
