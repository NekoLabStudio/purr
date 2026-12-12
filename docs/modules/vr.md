# VR

Games use Godot's OpenXR and the usual XR nodes, the same code on every platform. On Windows and Linux, OpenXR uses the player's own runtime, such as SteamVR or Meta's. On a Mac, where headset makers ship none, Purr has its own runtime, which shows the game in whichever of these headsets turns up, with nothing for the player to choose:

- PlayStation VR2 through Sony’s PC adapter (experimental). Connect it before starting the game.
- Meta Quest and other headsets with Valve's Steam Link app, on the same network. The Mac encodes the game and streams it while the Steam desktop client is running.
- Apple Vision Pro, on macOS 26 or later. macOS draws the game for the Vision Pro itself.

Turn on `xr/openxr/enabled` and `xr/shaders/enabled` in Project Settings, then start XR as usual:

```gdscript
func _ready() -> void:
	if VR.is_running():
		get_viewport().use_xr = true
```

## Turning VR on and off

On macOS, Windows and Linux, the player decides whether the game starts in a headset. It starts on a screen until they choose otherwise. Offer the choice in the game's settings, only where it applies:

```gdscript
vr_option.visible = VR.can_choose()
vr_option.button_pressed = VR.enabled

func _on_vr_option_toggled(on: bool) -> void:
	VR.enabled = on  # saved, and used from the next start
	VR.restart()     # or let it wait until the player next starts the game
```

`VR.can_choose()` is true when the game can play in a headset there (Purr's runtime on a Mac; an OpenXR runtime of the player's own, such as SteamVR, on Windows and Linux) and the launch didn't decide. OpenXR starts with the game, so a change takes effect when it next starts.

A launch can decide instead, and the option is then hidden:

- `-openxr` starts the game in a headset.
- `-novr` keeps it on the screen (and wins if both are given).
- Godot's own `--xr-mode on` and `--xr-mode off` do the same.

On Steam, add a launch option with `-openxr` as "Launch in VR" and, if you like, one with `-novr` for the desktop. Limit the `-novr` one to Windows and Linux: there's no SteamVR on a Mac, so Mac players keep the choice in the game.

Other platforms build for a headset or they don't, and OpenXR starts as the project says.

macOS exports include the runtime when the export preset's **Include VR Runtime** option (`xr/include_vr_runtime`) is on. It's on by default when `xr/openxr/enabled` is, so a game without VR carries none of it. A game that turns OpenXR on as it starts, through a settings override or `--xr-mode`, leaves `xr/openxr/enabled` off in its project, so turn the option on in its macOS preset. A player can still pick another runtime with the `XR_RUNTIME_JSON` environment variable.

## Foveated rendering

On Windows and Linux, the edges of each eye's view are drawn more coarsely, where the headset's lenses blur them anyway, which saves much of the GPU's work in a headset. Purr turns it on when VR starts: through the headset runtime's own foveation where it has it (Meta's), and otherwise with variable-rate shading on GPUs that have it, with Vulkan and Direct3D 12. A project that sets `xr/openxr/foveation_level` or `rendering/vrs/mode` itself keeps its own values. MSAA turns the runtime's foveation off.

On a Mac the game draws both eyes in full. Steam Link reduces the detail at the edges when encoding the picture.

## PlayStation VR2

This is experimental and has yet to be tested on a headset. Connect the powered Sony PC adapter to DisplayPort and USB 3, then plug the headset into the adapter. In macOS Displays, extend the desktop to the headset at 4000 × 2040 and 90 or 120 Hz. Keep the monitor as the main display. Close other apps that use the headset.

When VR starts, a wired headset with working tracking takes priority over Steam Link and Vision Pro. Otherwise the game looks for a wireless headset as usual. To try it, run `purr --path samples/vr_streamer -openxr`. Check `logs/vr.log` in the game's data folder for the selected display rate. Restart the game after unplugging or reconnecting the headset.

Purr tracks head rotation and position and reads the lens spacing dial. Press the visor's function button to recentre the OpenXR local space. The stage assumes a seated eye height of 1.2 metres. There is no room boundary or eye tracking. Sound follows the Mac's output setting.

### Sense controllers

Pair each controller with the Mac over Bluetooth. Leave `xr/controllers` on. The controllers use the same OpenXR Touch bindings as Steam Link. Square and triangle map to X and Y, cross and circle to A and B. The sticks, analogue triggers, grip buttons, touch sensors and vibration are available through `XRController3D`.

By default the controllers track rotation only. The runtime estimates gyroscope bias while the hand is still and predicts rotation for the requested OpenXR display time. Hold both controllers still and facing forwards at startup. If yaw drifts, face forwards with both controllers and press the visor's function button to recentre. To check the bindings, run `purr --path samples/vr_streamer -openxr -- --controllers`. The sample prints each hand's inputs and rotation. Press square or cross for a short vibration.

`VR.get_streaming_stats()` reports each connected controller's battery fraction, charging state, trigger and grip proximity (0 to 1), grip touch and whether an optical position is available. For example, look for `left_battery`, `left_charging`, `left_trigger_proximity`, `left_grip_proximity`, `left_grip_touch` and `left_position_tracked`. The right controller uses the same names starting with `right_`. Missing values are unknown. Haptics use ordinary vibration. Adaptive triggers and PCM haptics are unavailable.

#### Optical tracking research

The runtime can combine the headset's infrared detections with the controllers' inertial measurements. This requires measured camera calibration. No verified calibration ships with the engine. The tracker has been tested with synthetic data only.

To test a calibrated headset, set `PURR_VR_SENSE_CALIBRATION` to a text file with four rows in detector camera order. Each row consists of 13 whitespace-separated numbers, `x y z qx qy qz qw fx fy cx cy k1 k2`. The camera pose is in OpenXR head space in metres with a unit quaternion. Focal lengths and principal point use the 508 × 508 detector coordinates, positive Y down. The last two numbers are radial distortion coefficients for the normalised pinhole model, with scale `1 + k1*r² + k2*r⁴`.

With a valid file and detector stream the runtime requests timed infrared pulses over Bluetooth. It triangulates detections across cameras and fits the ring geometry to each hand's measured rotation. A fix needs six distinct matches. The reported position is the ring centre. Ambiguous or stale fixes fall back to rotation only. Keep both hands facing forwards when recentring. The detector layout follows [PSVR2 protocol observations](https://github.com/ctrl-shift-win-b/PSVR2-Documentation), and the [LED geometry](https://monado.pages.freedesktop.org/monado/pssense__led__model_8h_source.html) comes from Monado.

## Steam Link

Start the Steam desktop client on the Mac and run the game in VR. Steam Link waits for Steam and stops streaming if Steam quits. There's no Steamworks sign-in or store ownership check. SteamVR itself isn't needed on the Mac. PlayStation VR2 and Vision Pro work independently of Steam.

The streamer recognises Quest models, PICO 4 and 4 Ultra, Neo3, VIVE XR Elite, Focus Vision and Steam Frame. It saves the headset's optics and panel size for the next launch. Devices must speak the Steam Link VR protocol. The new profiles and Steam Frame gaze path have yet to be tested on hardware. There is no Mac driver for a dedicated wireless adapter in Purr.

The player opens Steam Link on the headset. The Mac shows up in its list as the Mac's name followed by "(VR)". The first time, the headset shows a PIN and the game asks for it in a small sheet; after that, every game made with Purr on that Mac is paired. When VR starts in the game, the picture appears in the headset, with the game's sound.

The first time a player starts VR, macOS asks them to allow the game on the local network (to find headsets) and to record its own audio (the Mac sends only the game's sound). Exports add the explanations macOS shows, naming the game, unless the export preset already sets them, and turn on what the game needs to be signed with: the audio input entitlement and, in the App Sandbox, network access both ways.

The headset's controllers reach the game as OpenXR's Meta Touch controller (`/interaction_profiles/oculus/touch_controller`). Bind actions for it in the action map, as Godot's default one does, and use `XRController3D` as usual. Haptics work too. A game that's played with a pad, a wheel or the keyboard can turn controllers off with `xr/controllers`.

When the player recentres on the headset (holding its system button), the game's `LOCAL` space moves to where they are and Godot's `OpenXRInterface` emits `pose_recentered`, as with any OpenXR runtime.

### Picture and sound

The streamer sends each eye as a half-width, half-height view and a full-detail inset. Together they have half the pixels of the original stereo picture. The inset follows recent gaze samples when available and otherwise sits straight ahead. For a full-resolution stream set `VR.foveated_streaming = false` before the next start.

The game follows the refresh rate the headset reports. `VR.bitrate` sets the ceiling in Mbit/s. With `VR.automatic_quality` on, the streamer reduces bitrate when jitter or decoding delays rise. It still responds to packet loss with automatic quality off. Only the game's audio is captured. If the game has no audio device yet, video continues and the streamer retries.

### Input

Enable `xr/openxr/extensions/hand_tracking` and leave `xr/controllers` on for OpenXR hand joints when the headset sends tracked hands. An index pinch maps to the trigger and curling the fingers maps to squeeze. The palm position and joint radii are estimates. Steam Link can supply stage bounds and separate aim and grip poses. Controller aim is estimated from the device profile offset. Tracking goes inactive when updates stop. A stalled connection does not reliably indicate whether someone is wearing the headset.

The following settings are off by default. Ask the player before using them.

- `xr/steam_link/eye_gaze` makes the latest head-relative gaze available through `VR.get_eye_gaze()`. The streamer can use gaze for the inset independently.
- `xr/steam_link/microphone` enables `VR.read_microphone_frames()`. Read the available 48 kHz mono frames regularly. The last 8192 frames fit in the buffer. The headset must also allow microphone audio.

### Connection and diagnostics

`VR.connection_state` distinguishes waiting for Steam, waiting for a headset, connecting, presenting and recovery. `VR.is_running()` only tells you whether OpenXR started. `VR.headset_name` and `VR.get_streaming_stats()` provide the device name, game and video frame rates, bitrate, timing in milliseconds, packet delivery, decoder resets, audio state and battery fractions as available. Press F8 in the sample or launch with `-- --stats` to see the figures. `VR.recenter()` resets the local origin on the next tracked pose. `VR.reconnect()` restarts the Steam Link listener without clearing pairing.

### Quest over USB

Connect a USB data cable and open Steam Link on the Quest. Allow USB networking if the headset asks. Keep Wi-Fi available for fallback. The streamer looks for Quest USB Ethernet on IPv4 and link-local IPv6 while continuing to announce on the LAN. It never changes the Mac's network settings. This path has been tested on loopback sockets only.

When the headset authenticates both routes for the same session and sends media traffic on both, USB takes priority. After 150 ms without USB traffic the streamer can accept the other authenticated path. If the headset only opens one route, unplugging the cable can require reconnecting in Steam Link. Check `VR.get_streaming_stats().get("transport")` for `usb` or `lan` once the stream starts. LAN includes Wi-Fi. The `ipv6` flag describes the active route.

#### Automatic developer mode fallback

If no native USB Ethernet interface appears after ten seconds, the streamer looks for an installed Android Debug Bridge (ADB). It requires one USB Quest with developer mode on, debugging authorised on this Mac and the USB function set to debugging only. It skips active streaming, file transfer, tethering, ambiguous devices and unauthorised connections. On an eligible headset it requests NCM (USB Ethernet) once per attachment. ADB carries no media. It may disconnect when the headset switches modes. The streamer never installs tools or requires administrator access. A sandbox can prevent a game from launching ADB.

Set `VR.quest_usb_adb = false` before the next start to leave USB debugging alone. External launchers can pass `--quest-usb-adb 0`. Native USB and Wi-Fi discovery continue with this option off.

#### Manual fallback

If firmware only supplies a static IPv4 address or macOS does not bring up the USB route, the source checkout includes an optional helper.

1. Install Android SDK Platform Tools, authorise the Mac on the headset and run `python3 support/quest-usb.py enable` from a source checkout.
2. Verify the new Ethernet interface and the headset's subnet. If the interface needs an address, the helper prints a temporary Mac address command. Check for conflicts with existing routes first. The helper never changes Mac network settings. Use `status` to check the headset address again. Firmware without a USB address may require DHCP.
3. Check the route to the headset uses the USB interface. Open Steam Link as usual. If the headset also sees the Mac over Wi-Fi, temporarily turn off headset Wi-Fi to confirm which route carries the stream.
4. Remove any temporary address with the printed command and run `python3 support/quest-usb.py restore` to request the default USB mode. If ADB disappeared, reconnect the cable or restart the headset.

## Apple Vision Pro

When a Vision Pro is on the same network while VR runs, the game asks macOS to show it there: macOS asks which Vision Pro to use, and the player accepts on the headset. While it shows the game, Steam Link steps aside. A player who closes or declines it isn't asked again until the Vision Pro leaves the network or VR starts again. Without a Vision Pro around, nothing is asked. The Vision Pro tracks the head, but macOS doesn't pass on hands or controllers from a remote headset, so a Vision Pro suits games played with a pad, a wheel or the keyboard. The game's sound plays on the Mac.

## The player's choices on a Mac

On a Mac, `VR` also holds the player's choices for the headset, saved with the game's other data and used when VR next starts: the size each eye is drawn at (`eye_scale`), and for Steam Link the refresh rate, the bitrate and whether the Mac goes quiet while the headset plays the sound. A Vision Pro always runs at 90 Hz. See [VR](../reference/VR.md).

Drawing both eyes costs about the same as drawing them one at a time, with any anti-aliasing or upscaling (FSR, FSR 2, MetalFX), in Forward+ and Mobile.

## Limits

- The aim pose is the same as the grip pose for now, and the palm pose (`grip_surface`) isn't tracked.

The runtime's log is in the game's data folder, under `logs/vr.log`, and the Steam Link streamer's is `vr/streamer.log`. The streamer also writes its state to its standard output, one JSON object per line (`waiting`, `connected`, `stats`, `vision_pro` and the PIN events, listed in `streamer/src/status.rs`), for a program that starts it to show. The runtime and streamer must use the same shared frame layout (version 5). A program that starts the streamer itself sets `PURR_VR_STREAMER=external` for the game, so the runtime doesn't start another. The desktop client check still applies. Integrators opting out pass `--require-steam 0` directly to the streamer. A player settings file cannot disable it. External launchers read status from stdout themselves and can send `reconnect` on stdin to end a session before starting a fresh process. `samples/vr_streamer` starts XR in a small scene: run it with `-openxr`.
