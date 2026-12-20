extends VBoxContainer

var service := Engine.get_singleton("AppleSignIn") if Engine.has_singleton("AppleSignIn") else null
var user_id := ""

func _ready() -> void:
	if not service or not service.is_available():
		$SignIn.disabled = true
		$Status.text = "Sign in requires a configured Apple build."
		return
	service.credential_revoked.connect(_revoked)
	$SignIn.pressed.connect(_authorize)
	$SignIn.grab_focus()

func _authorize() -> void:
	$SignIn.disabled = true
	$Status.text = "Waiting for Apple…"
	var result: Dictionary = await service.authorize()
	$SignIn.disabled = false
	if not result.ok:
		$Status.text = result.error
		return
	user_id = result.user_id
	_check(user_id)

func _check(expected_id: String) -> void:
	var result: Dictionary = await service.get_credential_state(expected_id)
	if user_id != expected_id:
		return
	if not result.ok:
		$Status.text = "Could not verify account"
	elif result.state == service.CREDENTIAL_AUTHORIZED:
		$Status.text = "Credential authorised"
	else:
		_revoked()

func _revoked() -> void:
	user_id = ""
	$Status.text = "Sign in again"

func _notification(what: int) -> void:
	if what == NOTIFICATION_APPLICATION_FOCUS_IN and not user_id.is_empty():
		_check(user_id)
