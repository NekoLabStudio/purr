extends VBoxContainer
## Each participant adds one to a shared counter. Whoever reaches twelve wins.

const Turns := preload("res://turns.gd")

var status := Label.new()
var matches := OptionButton.new()
var count := OptionButton.new()
var action := Button.new()
var selected: GameCenterTurnBasedMatch
var details := {}
var total := 0
var busy := false
var refresh_pending := false
var preferred_id := ""
var ready_for_events := false


func _ready() -> void:
	status.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(status)
	for n in range(2, 5):
		count.add_item("%d players" % n, n)
	add_child(count)
	add_button("Find opponents", find_opponents)
	add_button("Invite friends or open a match", open_picker)
	add_button("Refresh", refresh)
	matches.item_selected.connect(select_match)
	add_child(matches)
	action.pressed.connect(play)
	add_child(action)
	action.hide()
	GameCenter.turn_based_events_pending.connect(refresh)
	GameCenter.authentication_changed.connect(account_changed)
	lock_controls(true)
	status.text = "Signing in…"
	var signed_in: Dictionary = await GameCenter.authenticate()
	ready_for_events = true
	lock_controls(false)
	if not signed_in.ok:
		status.text = signed_in.message
		return
	count.grab_focus()
	refresh()


func add_button(title: String, callback: Callable) -> void:
	var button := Button.new()
	button.text = title
	button.pressed.connect(callback)
	add_child(button)


func lock_controls(value: bool) -> void:
	busy = value
	for child in get_children():
		if child is BaseButton:
			child.disabled = value or GameCenter.is_multiplayer_restricted()
	if not value and refresh_pending:
		refresh_pending = false
		refresh.call_deferred()


func _notification(what: int) -> void:
	if what == NOTIFICATION_APPLICATION_RESUMED or what == NOTIFICATION_APPLICATION_FOCUS_IN:
		if ready_for_events:
			refresh.call_deferred()


func account_changed() -> void:
	preferred_id = ""
	selected = null
	details.clear()
	matches.clear()
	action.hide()
	status.text = "Waiting for Game Center."
	if ready_for_events:
		refresh.call_deferred()


func open_picker() -> void:
	var n := count.get_selected_id()
	var error := GameCenter.show_turn_based_matchmaker(n, n)
	if error != OK:
		status.text = error_string(error)


func find_opponents() -> void:
	lock_controls(true)
	status.text = "Looking for opponents…"
	var n := count.get_selected_id()
	var result: Dictionary = await GameCenter.find_turn_based_match(n, n)
	lock_controls(false)
	if not result.ok:
		status.text = result.message
		return
	preferred_id = result["match"].get_match_id()
	refresh()


func refresh() -> void:
	if not ready_for_events or busy:
		refresh_pending = true
		return
	if GameCenter.is_multiplayer_restricted():
		lock_controls(false)
		status.text = "Sign in with a Game Center account that allows multiplayer."
		return
	for event in GameCenter.take_turn_based_events():
		if event.get("active", false) or event.get("picker_open", false):
			preferred_id = event.match_id
		if event.type == GameCenter.TURN_PICKER_FAILED:
			status.text = event.message
			return
	lock_controls(true)
	action.hide()
	var result: Dictionary = await GameCenter.get_turn_based_matches()
	matches.clear()
	if not result.ok:
		status.text = result.message
		lock_controls(false)
		return
	for game in result.matches:
		var info: Dictionary = game.get_details()
		if info.is_empty():
			continue
		var title := "Match %d • %d players" % [matches.item_count + 1, info.participants.size()]
		if info.local >= 0 and info.participants[info.local].status == GameCenterTurnBasedMatch.PARTICIPANT_INVITED:
			title += " • Invitation"
		elif info.status == GameCenterTurnBasedMatch.MATCH_ENDED:
			title += " • Finished"
		elif info.current == info.local and info.local >= 0:
			title += " • Your turn"
		matches.add_item(title)
		matches.set_item_metadata(matches.item_count - 1, info.id)
		if preferred_id == info.id:
			matches.select(matches.item_count - 1)
	lock_controls(false)
	if matches.item_count:
		select_match(matches.selected)
	else:
		status.text = "Choose a player count and find opponents or invite friends."


func select_match(index: int) -> void:
	lock_controls(true)
	action.hide()
	preferred_id = matches.get_item_metadata(index)
	var result: Dictionary = await GameCenter.load_turn_based_match(preferred_id)
	if not result.ok:
		status.text = result.message
		lock_controls(false)
		return
	selected = result["match"]
	details = selected.get_details()
	if details.local >= 0 and details.participants[details.local].status == GameCenterTurnBasedMatch.PARTICIPANT_INVITED:
		status.text = "You have an invitation."
		action.text = "Accept invitation"
		action.show()
		lock_controls(false)
		return
	var loaded: Dictionary = await selected.load_data()
	lock_controls(false)
	if not loaded.ok or selected == null:
		status.text = loaded.get("message", "Player changed.")
		return
	details = selected.get_details()
	total = Turns.moves(loaded.data)
	if details.is_empty() or total < 0:
		status.text = "Unable to read this match."
		return
	status.text = "%d / 12 moves. " % total
	if details.status == GameCenterTurnBasedMatch.MATCH_ENDED:
		status.text += "Match finished."
	elif details.local >= 0 and details.current == details.local:
		status.text += "Your turn."
		action.text = "Add one and pass" if total < 11 else "Add one and win"
		action.show()
	else:
		status.text += "Waiting for another player."


func play() -> void:
	lock_controls(true)
	action.hide()
	var result: Dictionary
	if details.participants[details.local].status == GameCenterTurnBasedMatch.PARTICIPANT_INVITED:
		result = await selected.accept_invite()
	elif total == 11:
		var outcomes := PackedInt32Array()
		for player in details.participants:
			outcomes.append(player.outcome if player.outcome else GameCenterTurnBasedMatch.OUTCOME_LOST)
		outcomes[details.local] = GameCenterTurnBasedMatch.OUTCOME_WON
		result = await selected.end_match(PackedByteArray([12]), outcomes)
	else:
		var order := Turns.following(details.participants, details.local)
		result = await selected.end_turn(PackedByteArray([total + 1]), order)
	lock_controls(false)
	if not result.ok:
		status.text = "%s Refresh to check the latest turn." % result.message
		return
	refresh()
