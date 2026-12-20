# purr --headless --path samples/apple_services -s test.gd
extends SceneTree

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	if not Engine.has_singleton("SystemDialogs"):
		print("SKIP Apple-only services")
		quit()
		return
	var dialogs := Engine.get_singleton("SystemDialogs")
	var keychain := Engine.get_singleton("Keychain")
	var invalid: Array[Dictionary] = []
	invalid.append(await dialogs.import_document([], 0))
	invalid.append(await dialogs.export_document("../bad", PackedByteArray()))
	invalid.append(await dialogs.share_text(" "))
	invalid.append(await keychain.store("sample", PackedByteArray()))
	invalid.append(await keychain.retrieve(""))
	invalid.append(await keychain.remove(" "))
	for result in invalid:
		if result.ok or result.error != "invalid_argument" or result.message.is_empty():
			quit(1)
			return
	if not keychain.is_available():
		var reply: Dictionary = await keychain.retrieve("sample")
		if reply.ok or reply.error != "unconfigured":
			quit(1)
			return
	if not dialogs.supports_app_settings():
		var unsupported: Dictionary = await dialogs.open_app_settings()
		if unsupported.ok or unsupported.error != "unsupported":
			quit(1)
			return
	print("PASS dialog and credential validation without opening UI or changing Keychain")
	quit()
