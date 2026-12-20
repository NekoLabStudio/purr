extends SceneTree

const Turns := preload("res://turns.gd")


func _initialize() -> void:
	checks.call_deferred()


func checks() -> void:
	var players := [
		{"status": GameCenterTurnBasedMatch.PARTICIPANT_ACTIVE},
		{"status": GameCenterTurnBasedMatch.PARTICIPANT_DECLINED},
		{"status": GameCenterTurnBasedMatch.PARTICIPANT_ACTIVE},
		{"status": GameCenterTurnBasedMatch.PARTICIPANT_MATCHING},
	]
	if Turns.following(players, 2) != PackedInt32Array([3, 0]):
		fail("Turn order must wrap around and skip declined invitations.")
		return
	if Turns.moves(PackedByteArray()) != 0 or Turns.moves(PackedByteArray([12])) != 12:
		fail("Match data did not round-trip.")
		return
	if Turns.moves(PackedByteArray([13])) != -1 or Turns.moves(PackedByteArray([0, 1])) != -1:
		fail("Malformed data must be rejected.")
		return
	if not GameCenter.is_available():
		if GameCenter.show_turn_based_matchmaker(2, 4) != ERR_UNAUTHORIZED:
			fail("Unsigned build presented a picker.")
			return
		if GameCenter.cancel_turn_based_matchmaker() != ERR_DOES_NOT_EXIST:
			fail("Unexpected pending picker.")
			return
		for method in [GameCenter.get_turn_based_matches, GameCenter.load_turn_based_match.bind("missing"), GameCenter.find_turn_based_match.bind(2, 4)]:
			var answer: Dictionary = await method.call()
			if answer.ok or answer.error != "unavailable" or answer.message.is_empty():
				fail("Unexpected unsigned result.")
				return
		if not GameCenter.take_turn_based_events().is_empty():
			fail("Unexpected match event.")
			return
	quit()


func fail(message: String) -> void:
	push_error(message)
	quit(1)
