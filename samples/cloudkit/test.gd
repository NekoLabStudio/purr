# purr --headless --path samples/cloudkit -s test.gd
# This project must have no iCloud container for this test.
extends SceneTree

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	if not Engine.has_singleton("ICloud"):
		print("SKIP CloudKit requires an Apple build")
		quit()
		return
	var cloud := Engine.get_singleton("ICloud")
	if not cloud.get_container().is_empty():
		quit(1)
		return
	var db := ClassDB.class_get_integer_constant("ICloud", "DATABASE_PUBLIC")
	var notice: Dictionary = cloud.parse_notification({"aps": {}})
	if notice.ok or notice.error != "invalid_argument":
		quit(1)
		return
	var pending: Signal = cloud.query_records(db, "SampleNote")
	if cloud.cancel_operation(pending):
		quit(1)
		return
	var page: Dictionary = await pending
	var fetch: Dictionary = await cloud.fetch_records(db, ["test"])
	var write: Dictionary = await cloud.modify_records(db, [])
	var zones: Dictionary = await cloud.list_zones(db)
	var subscriptions: Dictionary = await cloud.list_subscriptions(db)
	var sharing: Dictionary = await cloud.create_share("Notes", "Shared notes")
	var metadata: Dictionary = await cloud.fetch_share_metadata("https://example.invalid")
	if cloud.can_show_share() or not cloud.take_share_invitations().is_empty():
		quit(1)
		return
	var queue: Dictionary = await cloud.queue_record_changes(db, [])
	var pending_changes: Dictionary = await cloud.list_pending_changes()
	var upload: Dictionary = await cloud.send_pending_changes("none")
	var discard: Dictionary = await cloud.discard_pending_changes("none")
	for result in [page, fetch, write, subscriptions, sharing, metadata, queue, pending_changes, upload, discard]:
		if result.ok or result.error != "unavailable" or result.message.is_empty():
			quit(1)
			return
	var unknown: Dictionary = await cloud.fetch_container_user("iCloud.example.undeclared")
	if unknown.ok or unknown.error != "unconfigured":
		quit(1)
		return
	var changes: Dictionary = await cloud.fetch_database_changes(db)
	var custom: Dictionary = await cloud.fetch_zone_changes(db, {"zone": "Notes"})
	for result in [zones, changes, custom]:
		if result.ok or result.error != "unsupported":
			quit(1)
			return
	print("PASS CloudKit unavailable database, unsupported zones and cancellation")
	quit()
