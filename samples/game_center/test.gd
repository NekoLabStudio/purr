extends SceneTree
## Run with an unsigned macOS editor. Never request authentication in an entitled build.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	if not Engine.has_singleton("GameCenter"):
		quit()
		return
	var center := Engine.get_singleton("GameCenter")
	if center.is_available():
		print("Skipping the unsigned Game Center checks in an entitled build.")
		quit()
		return
	var first: Signal = center.authenticate()
	var second: Signal = center.authenticate()
	var replies := []
	first.connect(func(result: Dictionary): replies.append(result))
	second.connect(func(result: Dictionary): replies.append(result))
	for frame in 10:
		await process_frame
		if replies.size() == 2:
			break
	if replies.size() != 2:
		push_error("Expected both authentication calls to settle.")
		quit(1)
		return
	for result in replies:
		if result.ok or result.error != "unavailable" or result.message.is_empty():
			push_error("Expected an unavailable error.")
			quit(1)
			return
	var access: Dictionary = await center.get_friends_authorization()
	if access.ok or access.error != "unavailable":
		push_error("Friends access must be unavailable without the entitlement.")
		quit(1)
		return
	if center.show_dashboard() != ERR_UNAUTHORIZED or center.show_player_profile("unknown") != ERR_UNAUTHORIZED or center.is_access_point_visible():
		push_error("An unsigned build cannot open Game Center.")
		quit(1)
		return
	if center.supports_activities() or not center.get_activity().is_empty():
		push_error("An unsigned app must not have an active Game Center activity.")
		quit(1)
		return
	var calls := [
		Callable(center, "get_activity_definitions"),
		Callable(center, "get_challenge_definitions"),
		Callable(center, "start_activity").bind("sample"),
		Callable(center, "get_achievement_descriptions"),
		Callable(center, "load_player_photo"),
		Callable(center, "load_achievement_image").bind("unknown"),
		Callable(center, "sync_achievements").bind("sample", {"first_steps": 50.0}),
		Callable(center, "get_leaderboard_sets"),
		Callable(center, "get_leaderboards"),
		Callable(center, "get_scores").bind("unknown"),
	]
	for operation in calls:
		var response: Dictionary = await operation.call()
		if response.ok or response.error != "unavailable":
			push_error("Unsigned request should fail without accessing GameKit.")
			quit(1)
			return
	var peer := GameCenterMultiplayerPeer.new()
	if peer.show_matchmaker(2, 4) != ERR_UNAUTHORIZED:
		push_error("Matchmaking must require Game Center.")
		quit(1)
		return
	if peer.reinvite_disconnected_player or peer.choose_best_host() != ERR_UNCONFIGURED:
		push_error("Unexpected initial peer configuration.")
		quit(1)
		return
	peer.reinvite_disconnected_player = true
	if not peer.reinvite_disconnected_player:
		push_error("The two-player reconnect preference was lost.")
		quit(1)
		return
	peer.close()
	if not center.is_authenticated():
		if not center.get_game_player_id().is_empty() or not center.get_player_alias().is_empty() or not center.is_multiplayer_restricted() or not center.is_personalized_communication_restricted():
			push_error("Signed-out players must have no identity or multiplayer access.")
			quit(1)
			return
	quit()
