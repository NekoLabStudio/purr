extends VBoxContainer
## Signs in to Game Center and reports an achievement and a score. Export it for macOS, iOS or
## tvOS with a bundle ID set up for Game Center in App Store Connect, and tick
## Entitlements > Game Center in the export preset. The achievement and leaderboard IDs below
## are placeholders: use ones from your game's App Store Connect record.

const ACHIEVEMENT_ID := "first_steps"
const LEADERBOARD_ID := "high_scores"

var status := Label.new()
var avatar := TextureRect.new()


func _ready() -> void:
	add_child(status)
	avatar.custom_minimum_size = Vector2(64, 64)
	avatar.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	avatar.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	add_child(avatar)
	if not Engine.has_singleton("GameCenter"):
		status.text = "Game Center is only on macOS, iOS, tvOS and visionOS."
		return
	GameCenter.authentication_changed.connect(_player_changed)
	var achievement := Button.new()
	achievement.text = "Unlock an achievement"
	achievement.pressed.connect(_report_achievement)
	add_child(achievement)

	var retry := Button.new()
	retry.text = "Sync saved achievement"
	retry.pressed.connect(_retry_achievement)
	add_child(retry)

	var score := Button.new()
	score.text = "Submit a score"
	score.pressed.connect(_submit_score)
	add_child(score)

	var dashboard := Button.new()
	dashboard.text = "Game Center dashboard"
	dashboard.pressed.connect(_dashboard)
	add_child(dashboard)

	var friends := Button.new()
	friends.text = "Check friends permission"
	friends.pressed.connect(_check_friends)
	add_child(friends)

	var photo := Button.new()
	photo.text = "Show my Game Center photo"
	photo.pressed.connect(_load_avatar)
	add_child(photo)

	var ranking := Button.new()
	ranking.text = "Show my ranking"
	ranking.pressed.connect(_load_ranking)
	add_child(ranking)

	_player_changed()
	status.text = "Signing in..."
	var signed_in: Dictionary = await GameCenter.authenticate()
	if not signed_in.ok:
		status.text = "Not signed in: %s" % signed_in.error
		return
	GameCenter.access_point_location = GameCenter.ACCESS_POINT_TOP_TRAILING
	GameCenter.access_point_active = true
	_player_changed()
	achievement.grab_focus()
	if Saves.is_ready():
		_retry_achievement(true)


func _dashboard() -> void:
	var error := GameCenter.show_dashboard()
	if error != OK:
		status.text = error_string(error)


func _check_friends() -> void:
	var result: Dictionary = await GameCenter.get_friends_authorization()
	if not result.ok:
		status.text = result.error
		return
	match result.status:
		GameCenter.FRIENDS_AUTHORIZED:
			status.text = "Friends access granted."
		GameCenter.FRIENDS_NOT_DETERMINED:
			status.text = "The game has not asked to load friends yet."
		GameCenter.FRIENDS_DENIED:
			status.text = "Friends access declined."
		GameCenter.FRIENDS_RESTRICTED:
			status.text = "Friends access restricted."


func _load_avatar() -> void:
	var result: Dictionary = await GameCenter.load_player_photo()
	if result.ok:
		avatar.texture = ImageTexture.create_from_image(result.image)
	else:
		status.text = result.message


func _load_ranking() -> void:
	var result: Dictionary = await GameCenter.get_scores(LEADERBOARD_ID, GameCenter.SCOPE_AROUND_PLAYER, 5)
	if not result.ok:
		status.text = result.message
	elif result.local.is_empty():
		status.text = "No score yet."
	else:
		status.text = "Rank %d of %d • %s" % [result.local.rank, result.total, result.local.formatted_score]


func _player_changed() -> void:
	avatar.texture = null
	if not GameCenter.is_authenticated():
		status.text = "Signed out."
	else:
		var multiplayer_status := "restricted" if GameCenter.is_multiplayer_restricted() else "allowed"
		status.text = "Signed in as %s. Multiplayer %s." % [GameCenter.get_player_name(), multiplayer_status]
	for child in get_children():
		if child is Button:
			child.disabled = not GameCenter.is_authenticated()


# This sample has a single permanent unlock. A game with multiple achievements
# should merge its progress before saving, retaining the best percentage per ID.
func _achievement_slot(player: String) -> String:
	return "gc_" + player.sha256_text().left(60)


func _report_achievement() -> void:
	var player := GameCenter.get_game_player_id()
	if player.is_empty() or not Saves.is_ready():
		status.text = "Waiting for a player and local saves."
		return
	if not Saves.save(_achievement_slot(player), {ACHIEVEMENT_ID: 100.0}):
		status.text = "Could not save achievement progress."
		return
	var result: Dictionary = await GameCenter.report_achievement(ACHIEVEMENT_ID)
	if player == GameCenter.get_game_player_id():
		status.text = "Achievement reported." if result.ok else "Saved locally. Retry when online."


func _retry_achievement(silent := false) -> void:
	var player := GameCenter.get_game_player_id()
	if player.is_empty() or not Saves.is_ready():
		status.text = "Waiting for a player and local saves."
		return
	var progress = Saves.load(_achievement_slot(player))
	if progress == null:
		if not silent:
			status.text = "No saved achievement for this player."
		return
	if not progress is Dictionary:
		status.text = "Invalid achievement save."
		return
	var result: Dictionary = await GameCenter.sync_achievements(player, progress)
	if player == GameCenter.get_game_player_id():
		status.text = "Progress synced." if result.ok else result.message


func _submit_score() -> void:
	var result: Dictionary = await GameCenter.submit_score(LEADERBOARD_ID, randi_range(1, 1000))
	status.text = "Score submitted." if result.ok else "Couldn't submit it: %s" % result.error
