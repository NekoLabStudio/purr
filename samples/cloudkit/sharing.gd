# Use this scene only in a signed development build with icloud/sharing enabled.
extends VBoxContainer

var cloud: Object
var pending: Array = []

func _ready() -> void:
	cloud = Engine.get_singleton("ICloud") if Engine.has_singleton("ICloud") else null
	if not cloud:
		$Status.text = "Requires an Apple build."
		return
	cloud.share_invitation_received.connect(refresh)
	cloud.account_changed.connect(account_changed)
	$Create.pressed.connect(create)
	$Accept.pressed.connect(accept)
	var status: Dictionary = await cloud.refresh_account()
	if not status.ok:
		$Status.text = status.message
		return
	refresh()

func account_changed() -> void:
	pending.clear()
	refresh()

func refresh() -> void:
	pending.append_array(cloud.take_share_invitations())
	$Create.disabled = not cloud.can_show_share()
	$Accept.disabled = pending.is_empty()
	if not pending.is_empty():
		$Status.text = "Invitation to " + pending.front().title
	elif cloud.is_available():
		$Status.text = "No pending invitations."
	else:
		$Status.text = "Waiting for iCloud."

func create() -> void:
	$Create.disabled = true
	var zone := "SampleNotes-" + str(Time.get_ticks_usec())
	var zones: Dictionary = await cloud.modify_zones([zone], [])
	if not zones.ok:
		$Status.text = zones.message
		return
	var created: Dictionary = await cloud.create_share(zone, "Shared notes")
	if not created.ok:
		$Status.text = created.message
		return
	var shown: Error = cloud.show_share(created.share)
	if shown != OK:
		$Status.text = error_string(shown)

func accept() -> void:
	$Accept.disabled = true
	var accepted: Dictionary = await cloud.accept_share(pending.pop_front())
	refresh()
	if not accepted.ok:
		$Status.text = accepted.message
		return
	var shared_db := ClassDB.class_get_integer_constant("ICloud", "DATABASE_SHARED")
	var zones: Dictionary = await cloud.list_zones(shared_db)
	$Status.text = "Shared zones: " + str(zones.zones.size()) if zones.ok else zones.message
