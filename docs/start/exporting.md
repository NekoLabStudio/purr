# Exporting

Install the [templates for your editor version](getting-started.md#install-export-templates). Choose Project > Export, add a preset for the target and select Export Project.

| Target | What to configure |
| --- | --- |
| macOS | Use a signed build for [Game Center and iCloud](../platforms/apple.md). OpenXR games include the [Mac VR runtime](../modules/vr.md). |
| Windows and Linux | Choose x86_64 for [Steam](../platforms/steam.md) or [Epic Online Services](../platforms/epic.md). |
| iOS and iPadOS | Configure the bundle ID and signing in Xcode. Enable the [Apple services](../platforms/apple.md) the game uses. |
| Apple TV | Use the [tvOS preset](../platforms/apple-tv.md) and test iCloud recovery. |
| Apple Vision Pro | Export a visionOS project for Xcode. |
| Android | Use Gradle for [Play Games or billing](../platforms/android.md). EOS also requires a 64-bit target. |

## Optional runtimes

Select your SDK directories in Editor Settings under Platforms. Enable `platforms/steam` for Steam desktop exports or `platforms/epic_online_services` for desktop, Android and iOS exports. You can enable both on desktop. Leave them off for games that use neither.

Purr checks the package against the target template before export. If the version is too old, install a newer package and select its folder. If the template lacks support, install matching templates built with the SDK.

## Export warnings

Purr warns at export time in these cases:

- On Apple TV, when saves would only be kept on the device. tvOS can delete a game's files when it needs space, so set up [iCloud saves](../platforms/apple.md#icloud-saves).
- On Apple platforms, when `icloud/container` is set but the export preset doesn't give the game that iCloud container.
- On Android, when Play Games or Google Play Billing is enabled but the preset doesn't use the Gradle build.

See [Apple TV](../platforms/apple-tv.md) for exporting to tvOS.

## Headsets

A game can also run on a headset itself, as Godot games do:

- Meta Quest (and other Android headsets): export for Android with the Gradle build, with Godot's [OpenXR vendors plugin](https://github.com/GodotVR/godot_openxr_vendors/releases) in the project's `addons/` folder. Purr leaves out the Asset Library, so download the plugin from its releases.
- Apple Vision Pro: export for visionOS, as in Godot. Purr's templates include it.

Playing in a headset from a computer needs neither: see [VR](../modules/vr.md).
