extends Label

func _ready() -> void:
	if not Engine.has_singleton("ICloud"):
		text = "CloudKit requires an Apple build."
		return
	var cloud := Engine.get_singleton("ICloud")
	var status: Dictionary = await cloud.refresh_account()
	if not status.ok:
		text = status.message
		return
	var private_db := ClassDB.class_get_integer_constant("ICloud", "DATABASE_PRIVATE")
	var public_db := ClassDB.class_get_integer_constant("ICloud", "DATABASE_PUBLIC")
	var record := {
		"name": "sample-" + str(Time.get_ticks_usec()),
		"type": "SampleNote",
		"fields": {"title": "Hello", "written": {"date": Time.get_unix_time_from_system()}}
	}
	var saved: Dictionary = await cloud.modify_records(private_db, [record])
	if not saved.ok:
		text = saved.message
		return
	var note: Dictionary = saved.records[0]
	note.fields.title = "Updated"
	var updated: Dictionary = await cloud.modify_records(private_db, [note])
	if not updated.ok:
		text = updated.message
		return
	var fetched: Dictionary = await cloud.fetch_records(private_db, [note.name])
	if not fetched.ok:
		text = fetched.message
		return
	text = "Private note: " + fetched.records[0].fields.title
	var page: Dictionary = await cloud.query_records(public_db, "SampleNote", {
		"filters": [["title", "==", "Hello"]], "fields": ["title"], "limit": 10
	})
	if page.ok:
		text += "\nPublic notes on first page: " + str(page.records.size())
	else:
		text += "\nPublic query: " + page.message
