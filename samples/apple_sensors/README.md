# Apple activity and location

The default project opts out of both services. Run `purr --headless --path samples/apple_sensors -s test.gd` in a macOS Purr editor. The test makes no permission requests to the system and never reads or writes personal data.

## Core Location

Set location/enabled and explain the purpose in location/usage_description. Export and sign the game. Test on macOS (11+ Intel or 13+ Apple Silicon), iPhone or iPad (15+), or Apple TV (26+). Check the first request, cancelling or denying access, reduced accuracy, loss of connectivity and permission changes in Settings. The sample displays only the accuracy estimate. No reading is saved. Do not assume that a cached coordinate represents the current location.

Apple TV supports one-shot location. Heading requires supported iPhone or iPad hardware. Check significant changes and circular monitoring separately. Monitoring can outlive this process. Explicitly remove registrations, and recheck state after launch. This module does not replay system events missed before the location manager starts.

Use background updates only for an essential feature. On iOS and iPadOS enable location/background_enabled, set location/background_description and confirm the exported location background mode. Stop updates when the feature ends. The system may suspend delivery. See [Core Location authorisation](https://developer.apple.com/documentation/corelocation/requesting-authorization-to-use-location-services).

## HealthKit

On iPhone (15+) or iPad (17+) enable HealthKit on a dedicated test app ID, refresh provisioning and set health/enabled and health/read_description. Follow [Apple's HealthKit guidance](https://developer.apple.com/documentation/healthkit/authorizing-access-to-health-data). The sample requests read-only step access after a button press. Test with synthetic activity in a simulator. Denying read access can produce empty results. A successful permission request does not establish consent to read.

Only enable health/write_enabled and health/write_description for apps that need to record genuine activity. Test writes using isolated simulator data, never a player's personal record. Request each write permission explicitly, check get_write_status and avoid duplicate submissions. Observe changes while running and query the desired interval on resume. HealthKit is unavailable on Apple TV and cannot access health data on macOS.

Keep health and location data out of logs, analytics and cloud saves. Review [Apple's App Review Guidelines](https://developer.apple.com/app-store/review/guidelines/#health-and-health-research) for permissible health and fitness uses and provide accurate privacy disclosures.
