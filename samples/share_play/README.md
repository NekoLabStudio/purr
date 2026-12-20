# SharePlay counter

Configure Group Activities for the same App ID on each platform, refresh the signing profiles and export a signed copy with the sample's SharePlay setting enabled. Use two devices and separate FaceTime users.

1. Start both copies without a call and check that sharing stays unavailable. Join a FaceTime call. Choose Share counter on one device, try cancelling, then activate and join on both devices.
2. Increment both counters. Add a third device and verify the combined total after it joins. Each participant shares only its own one-byte counter when membership changes.
3. Leave on one device and verify the other devices update their totals. End the call, reopen the sample and check that no values leak between sessions. Repeat after suspension and a network interruption.
4. Confirm that received values are treated as untrusted. The sample uses transient participant IDs and does not persist messages or send personal account details.

Run `purr --headless --path samples/share_play -s test.gd` to verify the inactive bridge. On macOS, compile the native inactive-state test with `xcrun swiftc -swift-version 5 modules/share_play/share_play.swift modules/share_play/tests/inactive.swift -o /tmp/share-play-test` and run that executable. Neither test establishes that a signed FaceTime session works.
