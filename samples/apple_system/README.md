# Accessible menu and device status

Run the project on macOS 11 or later, iOS or iPadOS 15 or later, or tvOS 26. No permissions, network connection or signing capability are needed. Use the keyboard, controller or Apple TV remote to move from the toggle to Apply. The label reports the resulting state even when announcements are unavailable. The sample has no motion or transparent controls and never relies on colour alone.

Test VoiceOver and Switch Control with a physical device. Check focus order, spoken names, state and activation on both controls. On Mac also try Full Keyboard Access. Switch Increase Contrast and Dynamic Type where available while running. Verify the heading, text sizing and menu layout. Godot supplies the control semantics when an accessibility driver is built in. Apple TV lacks Godot's AccessKit driver, so a native VoiceOver announcement alone cannot make a control tree navigable.

For profiling, attach Instruments with Points of Interest to a debug build. Apply settings and inspect the Game interval. Labels are public. Never include user data. Release templates disable these intervals. Combine DeviceStatus changes with DisplayServer.screen_get_refresh_rate() and the normal Godot profiler when diagnosing heat or energy usage. On mobile, monitor NOTIFICATION_OS_MEMORY_WARNING.

Run `purr --headless --path samples/apple_system -s test.gd` for a local check. This does not test a screen reader, a thermal transition or the contents of an Instruments trace.
