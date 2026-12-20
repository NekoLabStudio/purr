# Background transfers

Run `purr --headless --path samples/apple_transfers -s test.gd` with a macOS editor. The test rejects invalid inputs without network access. To run a transfer, export the scene with a unique bundle identifier. Sandboxed macOS exports require outgoing network access. The deployment floors are macOS 11 on Intel or 13 on Apple Silicon, iOS and iPadOS 15 and tvOS 26.

Use a small HTTPS file from a trusted test server. Do not put credentials or personal identifiers in URLs. Apple's transfer service can persist request information and follow redirects. The module disables shared cookies and credentials. Verify the downloaded content before using it. For uploads, use a test PUT endpoint that can safely accept repeat requests and a non-sensitive file under user://.

Start the download, suspend the game, reconnect after network loss and resume the app. Try cancellation using the returned ID. Confirm success, HTTP errors and cancellation in the completion receipts. Force quit can cancel tasks. The system controls scheduling. On Apple TV both the completed file and receipt are evictable. Treat a missing task and receipt as an unknown outcome.

The sample keeps receipts and downloaded files so they can be inspected across launches. Games should persist their own processing state, move successful downloads out of user://background_transfers and call acknowledge(id) once processing finishes. Deduplicate by transfer ID. A failed receipt write is reported through the live signal only.

Purr disables automatic app wake for these sessions. The upstream embedded application delegate finishes the background callback immediately after forwarding it. Purr reconnects to the existing session on a normal launch and uses the native delegate queue to save results. See [Apple’s background transfer guide](https://developer.apple.com/documentation/foundation/downloading-files-in-the-background).
