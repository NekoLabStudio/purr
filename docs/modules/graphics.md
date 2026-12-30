# Graphics settings

Purr chooses a graphics tier for the player's computer and applies it at startup. To let the player change it, set `display/graphics_tier` in [Options](options.md) to `"ultra"`, `"high"`, `"medium"` or `"low"`. Purr applies the new tier immediately and uses headset settings in VR.

## Apply a tier to your own settings

Listen for changes to adjust the rest of the scene. For example, a game can reduce crowd density on slower hardware.

```gdscript
func _ready() -> void:
	_apply_tier(Options.get_value("display/graphics_tier"))
	Options.changed.connect(func(key, value):
		if key == "display/graphics_tier":
			_apply_tier(value))


func _apply_tier(tier: String) -> void:
	crowd_density = { "ultra": 1.0, "high": 1.0, "medium": 0.6, "low": 0.3 }[tier]
```

## Configure the renderer manually

`RecommendedGraphics` defines `TIER_ULTRA`, `TIER_HIGH`, `TIER_MEDIUM` and `TIER_LOW`. To set the engine's settings yourself instead, turn off `rendering/graphics_tier/apply` in Project Settings. The option is still there for your menu, and `get_settings()` and `apply()` do the work:

```gdscript
RecommendedGraphics.apply(get_viewport(), RecommendedGraphics.get_settings(RecommendedGraphics.TIER_HIGH))
```

`get_tier()` is a first guess from the graphics card. It reads the card's generation and class from its name (an RTX 4070 is generation 40, class 70; an M4 Max is generation 4, Max), so cards that come out later get a sensible tier without an update. Laptop graphics sit a step below the desktop card of the same name, and integrated graphics (including phones, tablets and Apple TV) start low. Cards from families it doesn't know go by whether they're discrete.

`get_settings(tier)` returns a dictionary of viewport settings for upscaling, anti-aliasing, texture filtering and model detail. It also includes the sun's shadow size and contact shadows. Pass this dictionary to `apply()`.

### What changes between tiers

- Ultra and High add contact shadows where small objects meet the ground. Headsets skip this effect.
- Below Ultra, each tier limits the number of pixels rendered. A 4K, 5K or ultrawide display therefore needs more upscaling than a 1080p display.
- Low skips the sharpest mip level of 3D textures, saving about three quarters of their video memory. Only textures loaded after the change benefit. Restart the game to apply it to every texture.

Purr uses MetalFX on Apple devices and FSR elsewhere. Tiers with temporal anti-aliasing (TAA) use temporal upscaling.

In a headset, use `get_settings(tier, true)`. It never uses TAA, which smears as the head turns, and smooths with MSAA instead. The lower tiers limit the pixels drawn for each eye, so a high-resolution headset upscales more.

## Temporal upscaling

Forward+ can use AMD's signed upscaler on x86-64 Windows. Set the method and the render scale separately. The temporal upscaler smooths edges itself. Keep the player's AA preference so you can restore it when switching back to spatial scaling.

```gdscript
var view := get_viewport()
view.use_taa = false
view.msaa_3d = Viewport.MSAA_DISABLED
view.screen_space_aa = Viewport.SCREEN_SPACE_AA_DISABLED
view.scaling_3d_mode = Viewport.SCALING_3D_MODE_FSR_AUTO
view.scaling_3d_scale = 0.85
```

AMD chooses the provider according to the GPU and driver. The SDK includes FSR 4.1 and FSR 3.1. Run with `--verbose` to see the provider when the runtime reports it. The engine uses built-in FSR 2 if the SDK is absent, cannot create a context or the device lacks the required barriers. The native paths are Vulkan and Direct3D 12 with enhanced barriers. Other platforms use FSR 2 for this mode. This setting only upscales rendered frames.

To ship FSR Auto, enable **Rendering → Scaling 3D → Include FSR Runtime**. Windows editor and template packages include two loader DLLs, two upscaler DLLs and AMD's notices. The exporter copies all six files unchanged next to the executable, adding about 94 MB before compression. It reports an error if any are missing. For a local build, run `python3 support/install-fsr.py godot/bin` and use the same command with the directory of any custom Windows templates. Keep the notices with the DLLs. See [AMD's distribution terms](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/v2.4.0/docs/license.md).

### Headsets

The recommended tiers use spatial upscaling. To try temporal reconstruction, opt in on the stereo viewport. Use FSR Auto on Windows and `Viewport.SCALING_3D_MODE_METALFX_TEMPORAL` on supported Macs. Each eye keeps its own history with the same subpixel offset. Changing render scale preserves those histories.

On macOS, MetalFX Temporal uses the tone mapper's exposure. Stereo views on macOS 14.4 or later also use a reactive mask when the scaler supports it. This reduces the weight of earlier frames on transparent surfaces over geometry. The mask stays clear when the separate specular pass needs the alpha channel.

Run `purr --path samples/graphics --windowed -s stereo_upscaling.gd` to check the two output layers without a headset. On a Mac with MetalFX Temporal, run `purr --path samples/graphics --windowed -s stereo_motion.gd` to check motion vectors, exposure and mask clearing.

On a headset, compare both paths at the same scale. Check text, thin edges and moving objects while turning your head. Measure GPU frame time for both eyes together against the headset's refresh interval. Keep temporal upscaling optional until motion and frame timing have been checked on the target hardware.

## Indirect light in a streamed world

Use one `RadianceGrid` per environment. It stores diffuse light returned by nearby surfaces even when the camera faces away from them. A mirror, a second camera and both eyes use the same field. A 2D canvas needs no grid.

Give `RadianceGrid.voxelize` a centre in map coordinates, a probe spacing, an even width and the triangles from the nearby cells. Each entry pairs a packed array of vertices in triangle order with a linear diffuse colour or three sRGB bytes per triangle. Include geometry beyond the field edges. A grid of width 32 or greater can see another fourteen probe spacings on each side. Smaller grids need eight. Use the solid geometry you already stream. The grid cannot recover thin or missing walls.

Run voxelization and tracing on a worker with a snapshot of the geometry and lights. Reuse the grid when only the lighting changes. Give `trace` the direction towards the sun, its linear energy, linear sky energy and the active local emitters. Each emitter takes eleven floats in order, three for position, three for linear energy, range, three for the spot direction and the cosine of its outer angle. Use a cosine of -1 for an omni light. The grid shades receivers, so adding a lamp in empty space produces no bounce.

Call `publish` on the main thread with the environment, the current origin in map coordinates and the bytes from the worker. Keep a reference to the published grid until its replacement has finished. Coalesce nearby geometry changes into the next trace. Discard results from a previous quality tier. On an origin shift, call `rebase` with the new origin, even if a worker is still busy. Call `detach` when switching the effect off.

For a street, start with 24 probes across at 2.5 m spacing for stereo or constrained devices, and 32 at 2 m for a larger budget. The smaller field uses one diffuse bounce and about 45 KiB of texture storage. The larger uses two bounces and 288 KiB. One spherical trace per probe resolves the six directions of an ambient cube. Each surface samples the three directions facing its normal. Those sizes exclude CPU working memory. The smaller field stores the upper and lower hemispheres separately. Both fields fade out at the edges. This approximation can leak through sub-voxel geometry. Direct lighting and reflections still carry fine detail.

## Screen effects

Purr has the camera effects games usually reach for, as compositor effects: add them to a `Compositor` on the `WorldEnvironment` (or a `Camera3D`), in its `compositor_effects` list.

- `MotionBlurEffect`: what moves across the screen smeared along its motion, from the renderer's motion vectors. `shutter` is the share of each frame's motion smeared (0.5 is a film camera's).
- `LightShaftsEffect`: shafts of sunlight through the gaps between buildings, trees and clouds, towards the sun on screen.
- `LensFlareEffect`: a glare round the sun and coloured ghosts across the screen, fading as the sun goes behind something.
- `VignetteEffect`: the picture darkening towards its corners.
- `FilmGrainEffect`: fine noise that changes every frame, as on film.
- `ChromaticAberrationEffect`: red and blue spreading apart towards the edges.
- `LocalExposureEffect`: bright and dark parts of the picture each brought towards middle grey, as the eye adapts to both at once: a sunlit sky keeps its clouds while the street below still reads. Not in a headset.
- `WetSurfacesEffect`: the world getting wet with `Weather3D`'s rain, with puddles. See [Time of day and weather](time-of-day.md#wet-surfaces).

The sun is the brightest `DirectionalLight3D` lighting the scene, so light shafts and the flare follow it as it moves and take its colour. Each effect is one pass over the screen, drawn before tonemapping, in each eye in VR.

Leave motion blur out of the compositor used in VR: blur the player didn't cause by moving their head makes many people sick. A graphics menu can turn effects off with their `enabled`, as any compositor effect.

## Colour grading

A cave can feel colder, a market warmer and a stormy night bleaker. A `ColorGrade` is such a look (exposure, brightness, contrast, saturation, a tint and a colour lookup table), and a `ColorGradeVolume3D` gives it to a place: while the camera is inside the volume's box, the grade is blended into the camera's environment, fading in over `blend_distance` as the camera comes in.

A volume can follow the day and the weather instead, with `when`: a `global` volume set to night fades in as `TimeOfDay` turns to night, and one set to raining as `Weather3D`'s rain starts. Where volumes overlap, higher `priority` goes over lower, and `weight` fades one by hand, for a flashback. The environment is given back as it was once the last volume goes; in the editor it's left alone.

A lookup table is a `Texture3D` (red across, green down, blue through its layers), as `Environment` takes one; a tint or table is blended with the environment's own into a single table.

## Frame pacing

With vertical sync on, a frame stays on screen for a whole number of the screen's refreshes. A game that can't keep up with the screen shows some frames for one refresh and some for two, and moves unevenly even at 40 or 50 frames a second. So Purr caps the frame rate to the highest even share of the refresh rate the game holds (60, then 30 on a 60 Hz screen; 120, 60, then 40 on a 120 Hz one), and tries the faster rate again when the game has room, backing off for longer each time it doesn't hold. While dynamic resolution can still lower the resolution, it gets to try that first.

In a headset it only caps to 72 frames a second or more: below that, the headset's own reprojection does a better job. It leaves a game that sets `Engine.max_fps` alone, and doesn't count frames while the window is in the background. Turn it off with `display/window/vsync/even_frame_pacing`.

## Measuring

The GPU's time for each frame is the custom performance monitor `graphics/gpu_ms`, in the editor's Monitors tab or from `Performance.get_custom_monitor(&"graphics/gpu_ms")`. On a Mac it runs high: it counts the GPU waiting between batches of work, so measure with Instruments' Metal System Trace when the exact figure matters.

A first guess can't know how heavy the game is. `benchmark()` measures each tier in the game itself, best first, and keeps the first one that holds a frame rate:

```gdscript
const TIERS := ["ultra", "high", "medium", "low"]


func _on_use_recommended_pressed() -> void:
	await RecommendedGraphics.benchmark(func(tier): Options.set_value("display/graphics_tier", TIERS[tier]), 60.0)
```

Each tier is applied with your function, left to settle for a moment, then every frame is timed for a few seconds. A tier holds the frame rate when nine frames in ten are on time, so a tier that averages 60 but stutters doesn't pass. The whole run takes up to about 20 seconds. Run it somewhere representative of the game, such as behind the settings menu over a busy scene. It runs while the game is paused. The tier chosen stays applied.

Vertical sync and `Engine.max_fps` are switched off while it measures and put back after, so a 60 Hz display doesn't hide how fast a tier can go. In a headset, pass the headset's refresh rate: the headset paces the frames, and the benchmark measures whether each tier keeps up.

## Dynamic resolution

`DynamicResolution` changes the 3D resolution as the game runs to hold the frame rate. A heavy scene draws at a lower resolution and a light one at full size, and the upscaler makes up the difference. It's off until the game turns it on, so offer it as a setting:

```gdscript
func _apply_tier(tier: String) -> void:
	DynamicResolution.max_scale = get_viewport().scaling_3d_scale
	DynamicResolution.enabled = Options.get_value("game/dynamic_resolution")
```

On a screen with vertical sync, the automatic target is the lower of 60 frames per second and the display refresh rate. Turning off vertical sync allows the full rate. A headset uses its own refresh rate. In both cases, an explicit game cap through `Engine.max_fps` lowers the automatic target. For example, a 90 Hz headset drawing every third refresh has a 33.3 ms budget. A temporary cap imposed by `FramePacing` leaves the original target in effect so the picture can recover. Setting `target_fps` overrides the automatic target.

Resolution stays between `min_scale` (half size by default) and `max_scale`. In stereo, three consecutive expensive samples leave headroom for work already in flight. After a reduction, the controller measures whether fewer pixels actually helped before cutting the resolution again. This limits softness when geometry or shadows dominate a frame.

It measures how long the GPU takes to draw the 3D world, so it works with vertical sync on. When frames come late for reasons it can't see, such as other viewports drawing on the GPU, it leaves itself more room. If the game is held back by the CPU instead, lowering the resolution wouldn't help, so it doesn't.

It changes the main viewport unless you set `viewport`, for a game that draws its 3D world in a `SubViewport` (a headset's view drawn in one with `use_xr`, say).

It works with any upscaler. If the viewport has none, dynamic resolution selects a spatial upscaler in VR and follows the screen's TAA preference elsewhere. Turning it off restores the previous method and scale. It pauses during `benchmark()` so each tier is measured as configured.

## Long frames

`FrameBudget` says what made a frame long. Time your game's heavy work by name:

```gdscript
var started := Time.get_ticks_usec()
rebuild_paths()
FrameBudget.measure("paths", started)
```

A frame taking 40 ms or more (`frame_budget/long_frame_ms`) then prints what took its time, once a second at most:

```
Long frame: 63 ms (city 30.4 ms, paths 12.1 ms; the rest drawing and the engine's own).
```

Reports are on in debug builds, except headless ones, whose frames draw nothing. In release builds, turn on `frame_budget/report_in_release_builds`, or set `FrameBudget.reporting` from a playtest option. The `long_frame` signal gives each long frame with its measured work, to show in your own overlay or send with a bug report.

## Spreading heavy work

Work that can wait, such as building collision for what just loaded, runs a slice at a time within a budget each frame:

```gdscript
func _make_solid() -> bool:
	add_collision(waiting.pop_back())
	return not waiting.is_empty() # true: more to do next time

func _ready() -> void:
	FrameBudget.spread("collision", _make_solid, 2.0) # 2 ms a frame
```

The step is called again and again until it returns `false` or its object is freed. While nobody can see a slow frame (a fade to black, a loading screen), set `FrameBudget.screen_hidden` and spread work gets six times its budget.
