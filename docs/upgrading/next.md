# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

- [Steam Link on Mac](../modules/vr.md#steam-link) now requires the Steam desktop client running. External launchers can opt out with `--require-steam 0`. Rebuild the runtime and streamer together for shared frame layout 5. The streamer reports `connecting` before `connected` and sends audio status separately.
- Foveated streaming and automatic bitrate adjustment are on by default. Use `VR.foveated_streaming` and `VR.automatic_quality` for player choices. The game follows the headset’s actual refresh rate. The [VR guide](../modules/vr.md#steam-link) covers live diagnostics, recovery, hand tracking, optional microphone and gaze input, additional headset profiles and Quest USB networking.
- The Mac streamer now discovers [Quest USB Ethernet](../modules/vr.md#quest-over-usb) alongside Wi-Fi. By default it can use an installed ADB to switch an authorised developer-mode Quest from USB debugging to Ethernet. This can interrupt debugging. Set `VR.quest_usb_adb = false` to disable that fallback.
- Mac OpenXR games can try [PlayStation VR2](../modules/vr.md#playstation-vr2) with Sony’s PC adapter. Head tracking, stereo output and Bluetooth Sense controllers are experimental. Sense controllers gain drift correction, display-time prediction, battery status and finger proximity. Optical position tracking requires measured camera calibration and remains unverified. Sandboxed Mac exports with OpenXR enabled now request USB access and, with `xr/controllers` on, Bluetooth access.
