# purr --headless --path samples/saves -s test.gd
# Exercise the native PlayGames bindings with an in-memory replacement for the Android plugin.
extends SceneTree

class Billing:
	extends Object
	signal finished(id: int, result: Dictionary)
	signal changed(owned: Dictionary, prices: Dictionary)

	func isAvailable() -> bool:
		return true

	func start(ids: PackedStringArray) -> void:
		changed.emit({ids[0]: false}, {ids[0]: "£1"})

	func purchase(id: int, product: String) -> void:
		changed.emit({product: true}, {})
		finished.emit(id, {"ok": true})

	func restore(id: int) -> void:
		finished.emit(id, {"ok": false, "error": "cancelled", "message": "Cancelled"})

class Cloud:
	extends Object
	signal finished(id: int, result: Dictionary)
	var files := {}
	var offline := false
	var incomplete := false
	var defer_auth := false
	var defer_load := false
	var delayed_id := 0
	var during_download: Callable
	var account := "one"
	var writes := 0
	var during_upload: Callable

	func signIn(id: int, _interactive: bool) -> void:
		if defer_auth:
			delayed_id = id
			return
		finished.emit.call_deferred(id, {"ok": true, "player_id": account})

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
			if file.ends_with(".save"):
				DirAccess.remove_absolute(path.path_join(file))

func _initialize() -> void:
	create_timer(15).timeout.connect(func(): quit(2))
	run.call_deferred()

func run() -> void:
	Engine.register_singleton("PlayGamesAndroid", cloud)
	clear_cache()
	Saves.sync()
	check(await Saves.sync_finished and Saves.is_ready(), "silent sign-in and empty cloud")
	var guest := LocalPlayers.add_guest()
	check(guest.saves == null, "temporary guest")
	guest.remember("Ana")
	var id := guest.profile_id
	guest.saves.save("slot", {"level": 3})
	check(Saves.save("slot", 1, {"coins": 1}), "local write acknowledged")
	check(Saves.has_pending_uploads(), "pending before acknowledgement")
	check(await Saves.sync_finished and not Saves.has_pending_uploads(), "all slots acknowledged")
	check(cloud.files.size() == 3 and Saves.get_slots() == PackedStringArray(["slot"]), "independent profile and save records")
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
	await PlayGames.authenticate(false)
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
	cloud.defer_load = true
	var previous_read := PlayGames.load_file("purr_m-slot")
	cloud.defer_load = false
	cloud.account = "two"
	await PlayGames.authenticate()
	cloud.finished.emit(cloud.delayed_id, cloud.files["purr_m-slot"])
	var stale: Dictionary = await previous_read
	check(not stale.ok and stale.error == "account_changed" and not stale.has("data"), "direct file reads cannot cross sign-ins")
	var failed: Dictionary = await PlayGames.request_server_auth_code()
	check(not failed.ok and not failed.get("message", "").is_empty(), "immediate errors include a message")
	ProjectSettings.set_setting("saves/backend", "local")
	Saves.save("offline", Vector2(1, 2))
	check(Saves.load("offline") == Vector2(1, 2) and not Saves.has_pending_uploads(), "local saves need no sign-in")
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
	GooglePlayStore.load_products(["other"])
	billing.changed.emit({"example": true}, {"example": "£2"})
	check(not GooglePlayStore.owns("example") and GooglePlayStore.get_price("example").is_empty(), "ignore retired products")
	result = await GooglePlayStore.restore()
	check(not result.ok and result.error == "cancelled", "restore result")
	Engine.unregister_singleton("PurrStoreAndroid")
	billing.free()
	Engine.unregister_singleton("PlayGamesAndroid")
	cloud.free()
	quit(1 if failures else 0)
