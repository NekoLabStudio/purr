# Take turns

Use a dedicated app identifier with Game Center and multiplayer enabled. Sign the same project for two to four devices with separate Game Center players. Use a shared multiplayer compatibility group across platforms. The Apple TV build uses the remote to navigate buttons.

1. Choose the player count and invite friends through the native picker, or have everyone request the same player count automatically.
2. Accept a pending invitation. The current player adds one to a shared counter. Game Center stores each turn, so the devices can take turns without running at the same time.
3. Quit and reopen the game between moves. Pick the same match from the list and verify the counter. Try opening the game from a turn notification.
4. Disconnect before submitting. The game should report the error. Reconnect and refresh before retrying, since another device might have committed the turn.
5. Reach twelve and check that every device shows a finished match. Switch players and check that the previous player's matches disappear.

The sample stores no local drafts and sends only a single byte per turn. It demonstrates sequential turns. Exchanges, forfeits and timeouts require separate qualification. In an unsigned macOS editor, run `purr --headless --path samples/turn_based -s test.gd` to check the payload, participant ordering and unavailable-service paths.
