# purr --headless --path samples/saves -s test.gd
# Exercise the native PlayGames bindings with an in-memory replacement for the Android plugin.
extends SceneTree

class Billing:
	extends Object
	signal finished(id: int, result: Dictionary)
	signal state(snapshot: Dictionary)
	var generation: int
	var delayed_id := 0

	func isAvailable() -> bool:
		return true

	func catalogue(version, ids, _consumables, _subscriptions, _server) -> void:
		generation = version
		state.emit({"catalogue": generation, "status": "loading", "prices": {ids[0]: "£1"}})

	func purchase(id: int, product: String) -> void:
		state.emit({"catalogue": generation, "status": "ready", "owned": {product: true},
			"transactions": {"token": {"products": [product]}}})
		finished.emit(id, {"ok": true})

	func purchaseOffer(id, _product, _offer, _old, _mode, _account) -> void:
		delayed_id = id

	func restore(id: int) -> void:
		finished.emit(id, {"ok": false, "error": "cancelled", "message": "Cancelled"})

class Cloud:
	extends Object
	signal finished(id: int, result: Dictionary)
	signal resumed
	var available := true
	var files := {}
	var offline := false
	var incomplete := false
	var defer_auth := false
	var defer_load := false
	var delayed_id := 0
	var during_download: Callable
	var account := "one"
	var progress := []
	var resolutions := []
	var writes := 0
	var during_upload: Callable

	func servicesAvailable() -> bool:
		return available

	func setConflictPolicy(_policy: int) -> void:
		pass

	func signIn(id: int, _interactive: bool) -> void:
		if defer_auth:
			delayed_id = id
			return
		finished.emit.call_deferred(id, {"ok": true, "player_id": account})

	func unlockAchievement(key): progress.append(["unlock", key])
	func incrementAchievement(key, amount): progress.append(["increment", key, amount])
	func setAchievementSteps(key, steps): progress.append(["steps", key, steps])
	func reveal(key): progress.append(["reveal", key])
	func incrementEvent(key, amount): progress.append(["event", key, amount])
	func submitScore(key, score, tag): progress.append(["score", key, score, tag])

	func resolveSnapshot(id: int, key: String, second: bool) -> void:
		resolutions.append([account, key, second])
		finished.emit.call_deferred(id, {"ok": true})

	func listFiles(id: int, expected_player: String) -> void:
		if account != expected_player:
			finished.emit.call_deferred(id, {"ok": false, "error": "account_changed"})
			return
		if incomplete:
			finished.emit.call_deferred(id, {"ok": true})
			return
		finished.emit.call_deferred(id, {"ok": not offline, "files": [] if offline else files.values()})

	func loadFile(id: int, key: String, expected_player: String) -> void:
		assert(account == expected_player)
		if defer_load:
			delayed_id = id
			return
		if during_download.is_valid():
			var callback := during_download
			during_download = Callable()
			callback.call()
		finished.emit.call_deferred(id, files[key])

	func saveFile(id: int, key: String, data: PackedByteArray, description: String, expected_player: String) -> void:
		assert(account == expected_player)
		writes += 1
		if during_upload.is_valid():
			var callback := during_upload
			during_upload = Callable()
			callback.call()
		files[key] = {"name": key, "data": data, "description": description, "ok": true}
		finished.emit.call_deferred(id, {"ok": true})

var cloud := Cloud.new()
var failures := 0
var duplicate := false

func check(ok: bool, label: String) -> void:
	print("PASS " if ok else "FAIL ", label)
	if not ok:
		failures += 1

func clear_cache() -> void:
	var folder := "play_" + cloud.account.sha256_text()
	var controls := "user://input_bindings/" + folder
	if DirAccess.dir_exists_absolute(controls):
		for file in DirAccess.get_files_at(controls):
			if file.ends_with(".json"):
				DirAccess.remove_absolute(controls.path_join(file))
	var path := "user://purr/saves/" + folder
	if DirAccess.dir_exists_absolute(path):
		for file in DirAccess.get_files_at(path):
			if file.ends_with(".save") or file.begins_with("m-delete.save.corrupt"):
				DirAccess.remove_absolute(path.path_join(file))

func _initialize() -> void:
	create_timer(15).timeout.connect(func(): quit(2))
	run.call_deferred()

func check_resume_retries() -> void:
	# Use local saves here so only this test starts sign-in retries.
	cloud.progress.clear()
	cloud.defer_auth = true
	PlayGames.authenticate(false)
	PlayGames.submit_score("best", 42)
	var choice := PlayGames.resolve_snapshot("manual", true)
	check(cloud.resolutions.is_empty(), "snapshot choice waits for resume authentication")
	cloud.finished.emit(cloud.delayed_id, {"ok": false, "error": "player_unavailable", "message": "Offline"})
	var result: Dictionary = await choice
	check(result.error == "player_unavailable" and cloud.resolutions.is_empty(), "temporary failure preserves the unresolved snapshot")
	var retry := PlayGames.authenticate(false)
	cloud.finished.emit(cloud.delayed_id, {"ok": false, "error": "unavailable"})
	await retry
	check(cloud.progress.is_empty(), "no replay while the player is unknown")
	cloud.defer_auth = false
	await PlayGames.authenticate(false)
	await PlayGames.authenticate(false)
	check(cloud.progress == [["score", "best", 42, ""]], "the original player recovers queued progress exactly once after repeated failures")
	cloud.defer_auth = true
	PlayGames.authenticate(false)
	choice = PlayGames.resolve_snapshot("manual", true)
	check(cloud.resolutions.is_empty(), "retry also waits for authentication")
	cloud.finished.emit(cloud.delayed_id, {"ok": true, "player_id": cloud.account})
	result = await choice
	check(result.ok and cloud.resolutions == [[cloud.account, "manual", true]], "resolve once for the confirmed owner")
	cloud.progress.clear()
	retry = PlayGames.authenticate(false)
	PlayGames.increment_event("coins", 2)
	cloud.finished.emit(cloud.delayed_id, {"ok": false, "error": "unavailable"})
	await retry
	cloud.account = "one"
	cloud.defer_auth = false
	await PlayGames.authenticate(false)
	cloud.account = "two"
	await PlayGames.authenticate(false)
	check(cloud.progress.is_empty(), "a different login retires the queue even if the original player returns")

func run() -> void:
	Engine.register_singleton("PlayGamesAndroid", cloud)
	clear_cache()
	Saves.sync()
	check(await Saves.sync_finished and Saves.is_ready(), "silent sign-in and empty cloud")
	var original_player = LocalPlayers.player.saves
	var import_id := Crypto.new().generate_random_bytes(12).hex_encode()
	check(not original_player.get_device_import(import_id, "slot").claimed, "device import starts unbound")
	check(original_player.record_device_import(import_id, "slot", "", true), "claim before importing")
	check(original_player.get_device_import(import_id, "slot").revision == "", "interrupted import remains retryable")
	check(original_player.record_device_import(import_id, "slot", "v1", true), "complete import")
	check(original_player.get_device_import(import_id, "slot").revision == "v1", "receipt survives retry")
	check(Saves.get_sync_status().ready and Saves.get_sync_status().error.is_empty(), "sync status after empty restore")
	check(Saves.save("delete", PackedByteArray([1, 2, 3])) and await Saves.sync_finished, "save binary before deletion")
	var previous: Dictionary = cloud.files["purr_m-delete"].duplicate(true)
	check(Saves.remove("delete") and not Saves.has("delete") and not Saves.get_slots().has("delete"), "deletion hides local slot")
	check(Saves.get_slot_info("delete").pending and await Saves.sync_finished, "tombstone is uploaded")
	var tombstone: Dictionary = cloud.files["purr_m-delete"].duplicate(true)
	check(bytes_to_var(tombstone.data).deleted and not Saves.get_slot_info("delete").pending, "deletion is acknowledged")
	var cache := "user://purr/saves/play_" + cloud.account.sha256_text() + "/m-delete.save"
	var local: Dictionary = bytes_to_var(previous.data)
	local.base = local.revision
	var handle := FileAccess.open(cache, FileAccess.WRITE)
	handle.store_buffer(var_to_bytes(local))
	handle.close()
	Saves.sync()
	check(await Saves.sync_finished and not Saves.has("delete"), "unchanged second device accepts remote deletion")
	check(Saves.save("delete", "again") and await Saves.sync_finished and not Saves.get_slot_info("delete").deleted, "fresh save replaces tombstone")
	handle = FileAccess.open(cache, FileAccess.WRITE)
	handle.store_buffer(var_to_bytes({"bad": true}))
	handle.close()
	check(Saves.get_slot_info("delete").corrupt and not Saves.save("delete", 33), "unreadable save resists overwrite")
	Saves.sync()
	check(await Saves.sync_finished and Saves.load("delete") == "again" and FileAccess.file_exists(cache + ".corrupt"), "verified remote copy recovers damaged cache and preserves original")
	check(Saves.remove("delete") and await Saves.sync_finished, "remove recovered slot")
	var guest := LocalPlayers.add_guest()
	check(guest.saves == null, "temporary guest")
	guest.remember("Ana")
	var id := guest.profile_id
	guest.saves.save("slot", {"level": 3})
	check(Saves.save("slot", 1, {"coins": 1}), "local write acknowledged")
	check(Saves.has_pending_uploads(), "pending before acknowledgement")
	check(await Saves.sync_finished and not Saves.has_pending_uploads(), "all slots acknowledged")
	check(cloud.files.size() == 4 and Saves.get_slots() == PackedStringArray(["slot"]), "independent profile and save records")
	Options.set_value("game/subtitles", true)
	InputBindings.set_player_profile(1, id)
	InputBindings.bind("jump", {"key": "K"}, 1)
	InputBindings.bind("jump", {"key": "J"})
	check(await Saves.sync_finished, "preferences uploaded")
	clear_cache()
	cloud.account = "two"
	clear_cache()
	var first_files := cloud.files
	cloud.files = {}
	var identity_events := []
	var autosaves := []
	var on_option := func(key, _value):
		if key == "game/subtitles" and identity_events.is_empty():
			autosaves.append(Saves.save("old-progress", 99))
	Options.changed.connect(on_option)
	LocalPlayers.player_changed.connect(func(): identity_events.append("player"), CONNECT_ONE_SHOT)
	PlayGames.authentication_changed.connect(func(): identity_events.append("auth"), CONNECT_ONE_SHOT)
	cloud.defer_auth = true
	var switch_player := PlayGames.authenticate(false)
	PlayGames.increment_event("coins", 5)
	var stale_choice := PlayGames.resolve_snapshot("old", false)
	var choices := []
	stale_choice.connect(func(reply): choices.append(reply))
	cloud.defer_auth = false
	cloud.finished.emit(cloud.delayed_id, {"ok": true, "player_id": cloud.account})
	await switch_player
	Options.changed.disconnect(on_option)
	check(not original_player.record_device_import(import_id, "slot", "v2", true), "stale import rejected")
	check(not LocalPlayers.player.saves.record_device_import(import_id, "slot", "v2", true), "another account cannot claim the same data")
	check(autosaves == [false] and not Saves.has("old-progress"), "reject autosaves triggered by restoring another player's options")
	check(choices.size() == 1 and choices[0].error == "account_changed" and cloud.resolutions.is_empty(), "a snapshot choice cannot follow a different player")
	check(identity_events == ["player", "auth"], "notify the game before sign-in returns or an autosave can run")
	check(cloud.progress.is_empty(), "never replay progress for another player")
	check(not Options.get_value("game/subtitles"), "settings switched before the first save access")
	check(LocalPlayers.remembered.is_empty() and not Saves.has("slot"), "account isolation")
	check(not Options.get_value("game/subtitles") and InputBindings.get_bindings("jump").is_empty(), "account preferences isolated")
	check(InputBindings.get_bindings("jump", 1).is_empty(), "guest bindings isolated")
	cloud.account = "one"
	cloud.files = first_files
	var profile_key := "purr_r" + id
	var profile: Dictionary = cloud.files[profile_key]
	cloud.files.erase(profile_key)
	await PlayGames.authenticate(false)
	Saves.sync()
	check(not await Saves.sync_finished and not Saves.is_ready(), "missing profile keeps recovery pending")
	cloud.files[profile_key] = profile
	Saves.sync()
	check(await Saves.sync_finished, "restore after cache eviction")
	check(Saves.load("slot") == 1 and Saves.get_summary("slot").coins == 1, "primary save and summary")
	guest = LocalPlayers.remembered[0]
	check(guest.profile_id == id and guest.player_name == "Ana" and guest.saves.load("slot").level == 3, "profile restored with progress")
	check(Options.get_value("game/subtitles") and InputBindings.get_bindings("jump") == [{"key": "J"}], "primary preferences restored")
	check(InputBindings.get_bindings("jump", 1) == [{"key": "K"}], "guest bindings restored")
	guest.archive()
	check(LocalPlayers.archived.has(guest) and LocalPlayers.remembered.is_empty(), "archive")
	guest.restore()
	check(guest.saves.load("slot").level == 3, "restore archived profile")
	await Saves.sync_finished
	var before := cloud.writes
	cloud.offline = true
	Saves.save("slot", 2)
	check(not await Saves.sync_finished and cloud.writes == before and Saves.has_pending_uploads(), "failed listing never uploads")
	cloud.offline = false
	var file: Dictionary = cloud.files["purr_m-slot"]
	var record: Dictionary = bytes_to_var(file.data)
	record.revision = "remote"
	record.data = 3
	record.summary = {"stats": {"coins": 42}}
	Saves.conflict.connect(func(_slot, _local, remote): remote.stats.coins = 0, CONNECT_ONE_SHOT)
	file.data = var_to_bytes(record)
	file.description = JSON.stringify({"revision": "remote"})
	Saves.sync()
	check(not await Saves.sync_finished and Saves.load("slot") == 2, "divergent edit preserved")
	Saves.resolve_conflict("slot", false)
	check(Saves.load("slot") == 3 and not Saves.has_pending_uploads(), "choose cloud copy")
	check(Saves.get_summary("slot").stats.coins == 42, "conflict UI cannot mutate the stored cloud summary")
	cloud.during_upload = func(): Saves.save("slot", 5)
	Saves.save("slot", 4)
	await Saves.sync_finished
	check(Saves.has_pending_uploads(), "newer edit remains pending")
	await Saves.sync_finished
	check(bytes_to_var(cloud.files["purr_m-slot"].data).data == 5 and not Saves.has_pending_uploads(), "newer edit retried")
	cloud.offline = true
	Saves.save("slot", 6)
	await Saves.sync_finished
	cloud.offline = false
	file = cloud.files["purr_m-slot"]
	record = bytes_to_var(file.data)
	record.revision = "other"
	file.data = var_to_bytes(record)
	file.description = JSON.stringify({"revision": "other"})
	Saves.sync()
	await Saves.sync_finished
	cloud.during_download = func(): Saves.resolve_conflict("slot", true)
	Saves.sync()
	check(await Saves.sync_finished, "retry cannot reopen a conflict resolved during download")
	check(await Saves.sync_finished and bytes_to_var(cloud.files["purr_m-slot"].data).data == 6, "choose local copy")
	# Missing list data must never be interpreted as an empty cloud.
	before = cloud.writes
	cloud.incomplete = true
	Saves.sync()
	check(not await Saves.sync_finished and cloud.writes == before, "incomplete listing never uploads")
	cloud.incomplete = false

	# A stale snapshot body paired with a newer revision cannot replace the cache.
	file = cloud.files["purr_m-slot"]
	record = bytes_to_var(file.data)
	record.data = -1
	record.revision = "stale"
	file.data = var_to_bytes(record)
	file.description = JSON.stringify({"revision": "latest"})
	Saves.sync()
	check(not await Saves.sync_finished and Saves.load("slot") == 6, "reject inconsistent download")
	record.data = 7
	record.revision = "latest"
	file.data = var_to_bytes(record)
	cloud.during_download = func(): Saves.save("slot", 8)
	Saves.sync()
	check(not await Saves.sync_finished and Saves.load("slot") == 8, "local edit while downloading survives")
	Saves.resolve_conflict("slot", true)
	check(await Saves.sync_finished and bytes_to_var(cloud.files["purr_m-slot"].data).data == 8, "resolve concurrent edit")
	cloud.defer_auth = true
	var old_request := PlayGames.authenticate(false)
	cloud.defer_auth = false
	await PlayGames.authenticate(true)
	cloud.finished.emit(cloud.delayed_id, {"ok": false, "error": "not_signed_in"})
	await old_request
	check(PlayGames.get_player_id() == "one" and Saves.load("slot") == 8, "late sign-in cannot replace a newer identity")
	cloud.defer_auth = true
	cloud.resumed.emit()
	await process_frame
	PlayGames.unlock_achievement("first")
	PlayGames.increment_achievement("steps", 2)
	PlayGames.set_achievement_steps("steps", 4)
	PlayGames.reveal_achievement("secret")
	PlayGames.increment_event("coins", 3)
	PlayGames.submit_score("best", 12345678901, "tag")
	check(cloud.progress.is_empty(), "wait for resume sign-in before sending progress")
	var resumed := PlayGames.authenticate(false)
	cloud.defer_auth = false
	cloud.finished.emit(cloud.delayed_id, {"ok": true, "player_id": cloud.account})
	await resumed
	check(cloud.progress == [["unlock", "first"], ["increment", "steps", 2], ["steps", "steps", 4],
		["reveal", "secret"], ["event", "coins", 3], ["score", "best", 12345678901, "tag"]],
		"replay progress once in order when the same player resumes")
	# The platform switched players before the previous player's write went out.
	Saves.save("slot", 9)
	cloud.account = "two"
	cloud.files = {}
	check(await Saves.sync_finished and cloud.files.is_empty() and not Saves.has("slot"), "no pending upload crosses accounts")
	cloud.account = "one"
	cloud.files = first_files
	Saves.sync()
	check(await Saves.sync_finished and bytes_to_var(cloud.files["purr_m-slot"].data).data == 9, "resume the original player's upload")

	file = cloud.files["purr_m-slot"]
	record = bytes_to_var(file.data)
	record.revision = "immediate"
	record.data = 10
	file.data = var_to_bytes(record)
	file.description = JSON.stringify({"revision": "immediate"})
	LocalPlayers.player.saves.conflict.connect(func(slot, _local, _remote): Saves.resolve_conflict(slot, false), CONNECT_ONE_SHOT)
	Saves.conflict.connect(func(_slot, _local, _remote): duplicate = true, CONNECT_ONE_SHOT)
	Saves.save("slot", 11)
	check(await Saves.sync_finished and not duplicate and Saves.load("slot") == 10, "immediate conflict resolution is final")
	cloud.available = false
	cloud.resumed.emit()
	await process_frame
	check(not PlayGames.is_authenticated() and Saves.load("slot") == 10, "service loss retains this player's cache")
	check(Saves.save("outage", 20) and Saves.has_pending_uploads(), "offline edits stay pending")
	check(not await Saves.sync_finished, "no upload without authentication")
	cloud.available = true
	cloud.resumed.emit()
	check(Saves.load("outage") == 20, "cache survives reauthentication")
	check(await Saves.sync_finished and not Saves.has_pending_uploads() and bytes_to_var(cloud.files["purr_m-outage"].data).data == 20, "same player recovers offline progress")
	cloud.available = false
	cloud.resumed.emit()
	await process_frame
	check(Saves.save("outage", 21) and not await Saves.sync_finished, "second interruption leaves a pending save")
	cloud.account = "two"
	cloud.files = {}
	cloud.available = true
	cloud.resumed.emit()
	check(await Saves.sync_finished and not Saves.has("outage") and cloud.files.is_empty(), "recovering as a different player never uploads the old player's edits")
	cloud.account = "one"
	cloud.files = first_files
	await PlayGames.authenticate(false)
	Saves.sync()
	check(await Saves.sync_finished and bytes_to_var(cloud.files["purr_m-outage"].data).data == 21, "offline save returns to its original player")
	cloud.defer_load = true
	var previous_read := PlayGames.load_file("purr_m-slot")
	cloud.defer_load = false
	cloud.account = "two"
	await PlayGames.authenticate()
	check(not Saves.has("outage"), "a different player never inherits offline progress")
	cloud.finished.emit(cloud.delayed_id, cloud.files["purr_m-slot"])
	var stale: Dictionary = await previous_read
	check(not stale.ok and stale.error == "account_changed" and not stale.has("data"), "direct file reads cannot cross sign-ins")
	var failed: Dictionary = await PlayGames.request_server_auth_code()
	check(not failed.ok and not failed.get("message", "").is_empty(), "immediate errors include a message")
	ProjectSettings.set_setting("saves/backend", "local")
	Saves.save("offline", Vector2(1, 2))
	check(Saves.load("offline") == Vector2(1, 2) and not Saves.has_pending_uploads(), "local saves need no sign-in")
	await check_resume_retries()
	check(not GooglePlayStore.is_available(), "billing unavailable without plugin")
	var result: Dictionary = await GooglePlayStore.purchase("example")
	check(not result.ok and result.error == "unavailable", "unavailable purchase completes")
	var billing := Billing.new()
	Engine.register_singleton("PurrStoreAndroid", billing)
	check(not GooglePlayStore.is_available(), "billing stays disabled in a Play Games build")
	ProjectSettings.set_setting("google_play/billing", true)
	GooglePlayStore.load_products(["example"])
	check(GooglePlayStore.get_price("example") == "£1" and not GooglePlayStore.owns("example"), "store catalogue")
	result = await GooglePlayStore.purchase("example")
	check(result.ok and GooglePlayStore.owns("example") and GooglePlayStore.get_price("example").is_empty(), "store ownership and price refresh")
	billing.state.emit.call_deferred({"catalogue": billing.generation, "status": "ready",
		"owned": {"example": true}, "prices": {"example": "£2"},
		"transactions": {"old_token": {"products": ["example"]}}, "details": {"example": {"available": true}}})
	GooglePlayStore.load_products(["other"])
	await process_frame
	check(not GooglePlayStore.are_entitlements_ready() and GooglePlayStore.get_entitlement_state("other") == "loading", "old catalogue cannot finish a newer load")
	check(GooglePlayStore.get_transactions().is_empty() and GooglePlayStore.get_product_details("example").is_empty(), "retired transactions and products stay retired")
	check(not GooglePlayStore.owns("example") and GooglePlayStore.get_price("example").is_empty(), "ignore retired products")
	GooglePlayStore.load_catalogue(["item"], ["coins"], [], true)
	var purchase := GooglePlayStore.purchase("coins")
	GooglePlayStore.load_products(["unused"])
	GooglePlayStore.load_products(["replacement"])
	result = await purchase
	check(result.ok and GooglePlayStore.get_transactions().get("token", {}).get("products") == ["coins"],
		"purchase token survives catalogue replacement until delivery")
	await process_frame
	check(GooglePlayStore.get_price("replacement") == "£1" and GooglePlayStore.get_transactions().is_empty(),
		"latest catalogue wins after purchase delivery")
	var offer := GooglePlayStore.purchase_offer("replacement", "offer", "", 0, "")
	var generation := billing.generation
	GooglePlayStore.load_products(["final"])
	check(billing.generation == generation, "offer keeps its catalogue during the payment flow")
	billing.finished.emit(billing.delayed_id, {"ok": false, "error": "cancelled"})
	result = await offer
	await process_frame
	check(not result.ok and GooglePlayStore.get_price("final") == "£1", "cancelled offer releases the catalogue")
	result = await GooglePlayStore.restore()
	check(not result.ok and result.error == "cancelled", "restore result")
	Engine.unregister_singleton("PurrStoreAndroid")
	billing.free()
	var transitions := []
	PlayGames.authentication_changed.connect(func(): transitions.append(PlayGames.get_player_id()))
	cloud.available = false
	cloud.resumed.emit()
	await process_frame
	check(not PlayGames.is_available() and not PlayGames.is_authenticated(), "resume without services clears the player")
	var unavailable: Dictionary = await PlayGames.authenticate(false)
	check(not unavailable.ok and unavailable.error == "unavailable", "unavailable authentication always completes")
	cloud.available = true
	cloud.resumed.emit()
	for frame in 4:
		await process_frame
	check(transitions == ["", cloud.account], "resume authenticates once after service recovery")
	var invalid_name: Dictionary = await PlayGames.load_file("x".repeat(101))
	check(not invalid_name.ok and invalid_name.error == "invalid_name", "reject overlong snapshot names before JNI")
	Engine.unregister_singleton("PlayGamesAndroid")
	cloud.free()
	quit(1 if failures else 0)
