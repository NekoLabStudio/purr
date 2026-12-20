# Apple controllers and Core Haptics

Run `purr --headless --path samples/apple_input -s test.gd` in a macOS editor. The test parses an Apple Haptic and Audio Pattern (AHAP) and checks invalid inputs without playing any effect.

The scene runs on macOS (11+ Intel, 13+ Apple Silicon), iPhone and iPad (15+) and Apple TV (26+). No additional permissions or entitlements are required. Include `*.ahap` in the export's non-resource filters. The scene works offline. Turn down or disable feedback when the player requests it. Only request discovery after an explicit action.

1. Connect a controller and choose it from the list. Check the product category, feedback support and system glyph. Remap buttons in Settings and check that the glyph updates on systems with mapping notifications. Test connection loss while playing a pattern.
2. Select built-in hardware on an iPhone and compare the pulse and double tap. Suspend and resume during playback, then request another pattern. Simulators cannot establish hardware behaviour.
3. On a compatible controller inspect get_info for battery, haptic localities and optional features. Test manual motion activation, adaptive triggers and lights separately. Return triggers to TRIGGER_OFF and disable manual motion after use.
4. On iOS or iPadOS try connect_virtual_controller, check controller_connected, then disconnect. On Apple TV use the Siri Remote to navigate focus, select a gamepad and press Menu to go back.

Continue using Input and InputBindings for gameplay and assignments, including keyboard and mouse events. Purr already handles Siri Remote navigation. Apple controller IDs identify native connections and cannot be matched by array index to SDL joypad IDs. Use GameController.get_inputs for an explicit controller identification press when assigning additional feedback. Device motion remains in Input.get_accelerometer, get_gravity, get_gyroscope and get_magnetometer where available. Use DisplayServer for screen orientation. Controller motion is independent.
