# purr --headless --path samples/saves -s icloud_test.gd
# No credentials or remote access. This sample has no iCloud container.
extends SceneTree

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	if not Engine.has_singleton("ICloud"):
		print("SKIP ICloud is only built for Apple platforms")
		quit()
		return
	var cloud := Engine.get_singleton("ICloud")
	if cloud.get_container() != "" or cloud.is_available() or cloud.get_account_status() != ClassDB.class_get_integer_constant("ICloud", "ACCOUNT_UNCONFIGURED"):
		quit(1)
		return
	if cloud.get_user_record_id() != "" or cloud.get_account_key() != "":
		quit(1)
		return
	var first: Signal = cloud.refresh_account()
	var second: Signal = cloud.refresh_account()
	var results: Array[Dictionary] = []
	first.connect(func(answer: Dictionary): results.append(answer))
	var result: Dictionary = await second
	if results.size() != 1 or results[0] != result or result.ok or result.error != "unconfigured" or result.message.is_empty():
		quit(1)
		return
	var files: Dictionary = await cloud.list_files()
	if files.ok or files.error != "unavailable":
		quit(1)
		return
	print("PASS unconfigured iCloud identity and concurrent deferred failures")
	quit()
