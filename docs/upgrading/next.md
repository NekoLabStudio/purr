# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## What's new

- [Apple exports](../platforms/apple.md#signing-xcode-projects) with automatic signing now default to Apple Development for Release builds. Clear any explicit Apple Distribution identity to use this default. Set the Release profile UUID separately if you previously relied on the Debug environment variable.
- [DeviceStatus](../reference/DeviceStatus.md) exposes active UIKit view divisions and notifies games when they change on iOS 27.1 and later.

- Rebuild Apple templates alongside the editor. iOS and tvOS exports now link native location and health handlers only when enabled. iOS accepts Icon Composer packages and tvOS preserves proportions when fitting square icons.
