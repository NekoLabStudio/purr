extends RefCounted
## Game rules for this sample. One byte stores the number of moves made.


static func moves(data: PackedByteArray) -> int:
	if data.is_empty():
		return 0
	if data.size() != 1 or data[0] > 12:
		return -1
	return data[0]


static func following(players: Array, current: int) -> PackedInt32Array:
	var order := PackedInt32Array()
	for distance in range(1, players.size()):
		var index := (current + distance) % players.size()
		var status: int = players[index].status
		if status in [GameCenterTurnBasedMatch.PARTICIPANT_ACTIVE, GameCenterTurnBasedMatch.PARTICIPANT_INVITED, GameCenterTurnBasedMatch.PARTICIPANT_MATCHING]:
			order.append(index)
	return order
