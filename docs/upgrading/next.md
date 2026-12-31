# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## What's new

- A compositor effect can call `RenderDataRD.request_post_draw_callback()` to draw at output resolution after upscaling and before the 2D canvas. The renderer supplies a framebuffer and an unjittered projection for each view, including both eyes in XR.
- Added `Viewport.SCALING_3D_MODE_FSR_AUTO` for Forward+ on Windows x86-64. Enable `rendering/scaling_3d/include_fsr_runtime` to ship the AMD runtime and notices. Temporal FSR and MetalFX now keep separate histories for each eye. Headset presets still use spatial upscaling.
- MetalFX Temporal now uses the scene's tone mapping exposure. On supported Macs, stereo views also give MetalFX a reactive mask to reduce trails behind transparent objects.
- Fixed stretched meshes and corrupted vertex attributes in Metal stereo views when motion vectors or extra vertex streams were in use.

- Added `RadianceGrid` for diffuse light from streamed geometry and nearby emitters. Cameras sharing an environment see the same indirect light.

- Updated upstream Godot from 4.8-rc1 to 4.8 stable.
- Build the checked-in sources directly. Remove patch and branding steps from custom build scripts. See the upstream integration instructions in the repository's contributing guide.
- The clustered renderer serves desktop, mobile and XR alongside the 2D canvas. Use Metal, Vulkan or Direct3D 12. The device must support 32 sampled images per stage. On devices below 64 the renderer reduces concurrent lightmaps and voxel volumes to make room for materials. A 32-image device has three free material slots. Check resource-heavy shaders against the target GPU. Remove explicit Mobile or Compatibility renderer arguments. For mobile the default cluster limit is 128 elements per type. Raise it if lights or decals drop out in dense scenes.
- Spot and omni light projectors now work without allocating a shadow map. Detect support with `OS.has_feature("unshadowed_light_projectors")`.
- Purr uses Parametric for all 3D display output. Remove assignments to `tonemap_mode`, `tonemap_white`, `tonemap_agx_white` and `tonemap_agx_contrast` and references to the former mode enums. The exposure and Parametric controls remain. At the server level use `environment_set_tonemap_exposure` and `environment_set_tonemap_parametric`. Rebuild extensions against the updated API. Offscreen HDR viewports retain scene values for compositing.
- Dynamic resolution filters isolated timing spikes and skips stale samples when the render size changes.
- Temporal anti-aliasing follows foreground motion at edges and rejects history outside the previous frame.
- Spatial fragment shaders can set `DIRECTIONAL_VISIBILITY` from 0 to 1 to attenuate light from directional sources. It defaults to 1 and leaves emission, indirect and positional light alone. Guard the assignment with `#ifdef PURR_DIRECTIONAL_VISIBILITY` when sharing shaders with an older runtime.
- [Apple exports](../platforms/apple.md#signing-xcode-projects) with automatic signing now default to Apple Development for Release builds. Clear any explicit Apple Distribution identity to use this default. Set the Release profile UUID separately if you previously relied on the Debug environment variable.
- [DeviceStatus](../reference/DeviceStatus.md) exposes active UIKit view divisions and notifies games when they change on iOS 27.1 and later.

- Rebuild Apple templates alongside the editor. iOS and tvOS exports now link native location and health handlers only when enabled. iOS accepts Icon Composer packages and tvOS preserves proportions when fitting square icons.
- Fixed reflection probes showing the contents of a reused atlas slot while their first capture was drawn. A probe now appears once its capture is finished.
- [ReflectionProbePool](../reference/ReflectionProbePool.md) fades probes in and out over `fade_time` and keeps the old capture until a new one covers it. `RadianceGrid.publish()` can ease from the field shown to the next one.
- Fixed a rare crash when several threads ran the same GDScript line for the first time, comparing or adding values with no declared type.
- Added `display/window/dpi/limit_to_panel` for macOS. With a scaled display mode, macOS has games draw more pixels than the panel has and shrinks the picture. Turned on, running projects draw the panel's own pixels, so `screen_get_max_scale()` may return a fraction such as 1.5. Off by default.
- `DynamicResolution.choose_upscaler` keeps a viewport on bilinear scaling when set to `false`, for players who turn upscaling off.
- The depth and normal pre-pass for contact shadows is now drawn only in views with a directional light that casts them. Before, turning contact shadows on for a project added it to every view, headsets included.
- Screens past 2560×1800 use larger light clusters and work out contact shadows at half size.
- Fixed screen-space reflections flickering where a ray ran out of steps before it hit anything.
- Temporal anti-aliasing no longer shimmers on thin repeating detail, such as slats and railings, in a view that isn't moving.
- `ReflectionProbe` with `UPDATE_ONCE` draws one face a frame. All six in one frame made that frame several milliseconds longer in dense scenes. A capture now takes five frames more to finish.
- Fixed MetalFX Temporal flickering in a strip along the right and bottom edges of the picture.
- MetalFX Temporal keeps still parts of the picture steady. Near full resolution, edges that weren't moving shimmered from frame to frame. It costs about 0.7 ms at 3840 × 2560 on an M4 Max and applies to views on a screen, not in a headset.
