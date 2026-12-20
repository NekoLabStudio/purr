# Optional actions for the TV sample. Call only from an explicit game or UI event.
extends Node


func player_summary() -> Dictionary:
	var login: Dictionary = await PlayGames.authenticate(false)
	if not login.ok:
		return login
	var achievements: Dictionary = await PlayGames.get_achievements()
	if not achievements.ok:
		return achievements
	var scores: Dictionary = await PlayGames.get_scores("board", PlayGames.SCOPE_GLOBAL, 10, PlayGames.WEEKLY)
	if not scores.ok:
		return scores
	return {"ok": true, "player": login.player_name, "scores": scores.scores, "achievements": achievements.achievements}


func share_friends() -> Dictionary:
	return await PlayGames.load_friends()


func choose_version(conflict: Dictionary, use_second: bool) -> Dictionary:
	# Show both versions and obtain a choice before calling this.
	var result: Dictionary = await PlayGames.resolve_snapshot(conflict.conflict_id, use_second)
	if result.ok:
		Saves.sync()
	return result


func load_store() -> void:
	GooglePlayStore.load_catalogue(["expansion"], ["coins"], ["pass"], true)


func buy_pass(selected_offer: Dictionary) -> Dictionary:
	return await GooglePlayStore.purchase_offer("pass", selected_offer.token, "", 0, "")


func deliver_coins(token: String, verify_and_record_once: Callable) -> Dictionary:
	# The backend must persist the grant under the verified token before consumption.
	var item: Dictionary = GooglePlayStore.get_transactions().get(token, {})
	if item.is_empty() or item.pending or item.suspended or not item.products.has("coins"):
		return {"ok": false, "error": "not_purchased", "message": "No completed transaction"}
	if not await verify_and_record_once.call(token):
		return {"ok": false, "error": "unverified", "message": "Retry verification later"}
	return await GooglePlayStore.consume(token)


func update_from_button() -> Dictionary:
	var info: Dictionary = await GooglePlay.check_update()
	if info.ok and info.get("flexible", false):
		return await GooglePlay.start_update(false)
	return info


func request_review_after_milestone() -> Dictionary:
	return await GooglePlay.request_review()


# Android key and mouse action codes used by the Play Games overlay.
const KEYS := {
	KEY_UP: 19, KEY_DOWN: 20, KEY_LEFT: 21, KEY_RIGHT: 22,
	KEY_COMMA: 55, KEY_PERIOD: 56, KEY_TAB: 61, KEY_SPACE: 62,
	KEY_ENTER: 66, KEY_BACKSPACE: 67, KEY_QUOTELEFT: 68, KEY_MINUS: 69,
	KEY_EQUAL: 70, KEY_BRACKETLEFT: 71, KEY_BRACKETRIGHT: 72, KEY_BACKSLASH: 73,
	KEY_SEMICOLON: 74, KEY_APOSTROPHE: 75, KEY_SLASH: 76, KEY_PAGEUP: 92,
	KEY_PAGEDOWN: 93, KEY_ESCAPE: 111, KEY_DELETE: 112, KEY_HOME: 122,
	KEY_END: 123, KEY_INSERT: 124, KEY_KP_ENTER: 160,
}
const BUTTONS := {
	MOUSE_BUTTON_LEFT: 10, MOUSE_BUTTON_RIGHT: 1, MOUSE_BUTTON_MIDDLE: 2,
	MOUSE_BUTTON_XBUTTON2: 3, MOUSE_BUTTON_XBUTTON1: 4,
	MOUSE_BUTTON_WHEEL_UP: 5, MOUSE_BUTTON_WHEEL_DOWN: 6,
}


# Read existing InputMap assignments after a rebind. IDs belong to the action, not its key.
func publish_controls() -> Dictionary:
	var bindings := []
	for action in ["accelerate", "select"]:
		if not InputMap.has_action(action):
			continue
		for event in InputMap.action_get_events(action):
			var binding := {"id": 1 if action == "accelerate" else 2, "name": action.capitalize()}
			if event is InputEventWithModifiers and (event.ctrl_pressed or event.alt_pressed or event.shift_pressed or event.meta_pressed):
				continue
			if event is InputEventKey:
				var key: int = event.physical_keycode if event.physical_keycode else event.keycode
				if key >= KEY_A and key <= KEY_Z:
					binding.key = 29 + key - KEY_A
				elif key >= KEY_0 and key <= KEY_9:
					binding.key = 7 + key - KEY_0
				elif key >= KEY_F1 and key <= KEY_F12:
					binding.key = 131 + key - KEY_F1
				elif key >= KEY_KP_0 and key <= KEY_KP_9:
					binding.key = 144 + key - KEY_KP_0
				elif KEYS.has(key):
					binding.key = KEYS[key]
				else:
					continue
			elif event is InputEventMouseButton and BUTTONS.has(event.button_index):
				binding.mouse = BUTTONS[event.button_index]
			else:
				continue
			bindings.append(binding)
			break
	if bindings.is_empty():
		return {"ok": false, "error": "no_bindings", "message": "Configure accelerate and select in the Input Map"}
	return await GooglePlay.set_input_map({"id": 10, "context": "Race", "remap": true, "actions": bindings})
