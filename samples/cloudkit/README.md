# CloudKit records

Use a development container and a signed Apple build. The sample writes one new private SampleNote on launch and queries the first page of matching public notes. It never publishes records. Use a disposable account for the test and remove sample notes when finished.

1. Enable iCloud with CloudKit in the app profile. Set `icloud/container` in Project Settings and export with the matching profile.
2. In CloudKit Console, create SampleNote with a String title and Date/Time written field. Add a queryable title index. Grant public read access only to data you intend to expose. Optionally add a public record titled Hello.
3. Sign into iCloud and run the signed app. Expect “Private note: Updated” and the number of public matches. An unconfigured editor build should show an error.
4. To test conflicts, retain an earlier revision and submit it again after the update. Check the returned error and any per-record errors before retrying with the latest revision.

The sample uses the default zones and keeps high-level saves local. For custom private zones use `modify_zones`, then pass the zone name in record options. Keep the save zone separate. CloudKit queries can lag writes. Use fetch by name for read-after-write tests.

The automated headless test exercises failure paths only and requires the unmodified project with no container configured.

## Sharing

Use two signed devices with different iCloud accounts. Enable `icloud/sharing` and select `sharing.tscn` as the main scene on both. On iPhone, iPad or Mac, press Create to make a fresh empty zone and choose an invitee in the system interface. Whole-zone sharing requires macOS 12 or later. On Apple TV the native sharing UI is unavailable.

Open the invitation on the second account, review the title, then press Accept. Confirm the shared zone appears. Repeat with the receiving app closed and while running. Revoke access on the owner device and confirm a fresh list no longer includes the zone. Delete the test zones in the owner's development database when finished. Invitations are account-specific and may need reopening after an account change.

## Incremental updates

Use a custom private or shared zone. Keep a separate record cache and token for every account, container, database, owner and zone. The example below reads a private zone for the active player. Keep pending local edits separate and merge them only after reconciliation.

```gdscript
func read_changes(zone: String, checkpoint: Dictionary) -> Dictionary:
    var options := {"zone": zone}
    if not checkpoint.is_empty():
        options.token = checkpoint
    var answer: Dictionary = await ICloud.fetch_zone_changes(ICloud.DATABASE_PRIVATE, options)
    if not answer.ok and answer.error in ["invalid_token", "token_expired"]:
        options.erase("token")
        answer = await ICloud.fetch_zone_changes(ICloud.DATABASE_PRIVATE, options)
    if answer.ok:
        answer.replace_index = not options.has("token")
    return answer
```

When successful, use the returned records to replace the index for a full read or apply updates and deletions for an incremental read. Store the new token atomically with the updated index. Avoid serialising native revision handles. Fetch a fresh record before writing after relaunch.

To verify, save a record from one device, request changes on another, then update and delete the same record. Compare incremental results with a full read. A token from another zone must produce an error. For a second container add its identifier to `icloud/containers`, include it in the provisioning profile and pass it as the `container` option. Public queries require their own refresh policy.

## Offline writes

After a successful account check, disconnect from the network. Queue a change to an existing fetched record, including its revision. On Apple TV only queue changes you can reconstruct after eviction.

```gdscript
func keep_edit(note: Dictionary) -> Dictionary:
    note.fields.title = "Edited offline"
    return await ICloud.queue_record_changes(ICloud.DATABASE_PRIVATE, [note])

func send_next() -> Dictionary:
    var reply: Dictionary = await ICloud.list_pending_changes()
    if not reply.ok or reply.changes.is_empty():
        return reply
    return await ICloud.send_pending_changes(reply.changes[0].id)
```

Restart, restore connectivity and call send_next. Confirm the batch disappears only on success. Repeat with a second device editing the same record. A conflict must preserve the pending batch until the game has fetched the server revision and resolved it. A crash between server acknowledgement and local removal can leave a committed change queued. Compare server data before resending, particularly for partial batches and deletions. Keep offline batches small because listing decodes every pending record including asset bytes.
