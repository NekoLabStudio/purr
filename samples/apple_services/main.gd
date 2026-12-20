extends VBoxContainer

const SAMPLE := "Hello from the document sample."

var dialogs: Object
var keychain: Object

func _ready() -> void:
	if not Engine.has_singleton("SystemDialogs"):
		$Status.text = "Requires an Apple build."
		return
	dialogs = Engine.get_singleton("SystemDialogs")
	keychain = Engine.get_singleton("Keychain")
	$Export.disabled = not dialogs.supports_documents()
	$Import.disabled = not dialogs.supports_documents()
	$Share.disabled = not dialogs.supports_sharing()
	$Settings.disabled = not dialogs.supports_app_settings()
	$Credential.disabled = not keychain.is_available()
	$Export.pressed.connect(func(): show_result(await dialogs.export_document("sample.txt", SAMPLE.to_utf8_buffer())))
	$Import.pressed.connect(import_file)
	$Share.pressed.connect(func(): show_result(await dialogs.share_text(SAMPLE)))
	$Settings.pressed.connect(func(): show_result(await dialogs.open_app_settings()))
	$Credential.pressed.connect(test_keychain)
	for action in [$Export, $Import, $Share, $Settings, $Credential]:
		if not action.disabled:
			action.grab_focus.call_deferred()
			break

func show_result(reply: Dictionary) -> void:
	$Status.text = "Done." if reply.ok else reply.message

func import_file() -> void:
	var answer: Dictionary = await dialogs.import_document(["txt"], 65536)
	if answer.ok:
		$Status.text = "Imported %d bytes." % answer.data.size()
	else:
		show_result(answer)

func test_keychain() -> void:
	$Credential.disabled = true
	var key := "temporary-" + Crypto.new().generate_random_bytes(16).hex_encode()
	var data := SAMPLE.to_utf8_buffer()
	var saved: Dictionary = await keychain.store(key, data)
	if saved.ok:
		var loaded: Dictionary = await keychain.retrieve(key)
		var removed: Dictionary = await keychain.remove(key)
		if not removed.ok:
			show_result(removed)
		elif not loaded.ok or loaded.data != data:
			$Status.text = "Credential round trip failed."
		else:
			$Status.text = "Credential verified and removed."
	else:
		show_result(saved)
	$Credential.disabled = false
