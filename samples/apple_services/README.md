# Native dialogs and Keychain

Use macOS 11+, iOS or iPadOS 15+, or Apple TV on tvOS 26. No network connection is needed for local documents or Keychain. Cloud providers and sharing destinations may need one.

1. For sandboxed Mac exports select Read-write in Codesign > Entitlements > App Sandbox > Files User Selected. Sign and export with the app's own bundle identifier. No shared keychain group is needed.
2. Save the sample file, select it again and check its byte count. Try cancelling the sheet and choosing a text file larger than 64 KiB. Importing arbitrary files is untrusted input. The example displays only their size.
3. Open the sharing panel and cancel. Check that cancelling leaves the scene usable. On iPad try rotating the device before opening the panel. Apple TV lacks both panels.
4. Open app settings where available. Verify app state again after resuming. macOS has no equivalent app-specific URL.
5. Test the temporary Keychain item in a signed export. The test stores a unique disposable key, verifies its bytes and removes it. Editor builds disable Keychain to avoid mixing projects. Do not use Keychain for large payloads or log real credentials.

Run `purr --headless --path samples/apple_services -s test.gd` for failure-path checks without using a real credential or opening system UI.
