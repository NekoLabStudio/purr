# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## What's new

- Updated upstream Godot to 4.8-rc1.
- Added `GeometryInstance3D.shadow_max_distance` to cap directional shadow casting by distance per mesh.
- Optimised clustered Forward+ rendering passes: half-resolution interleaved SSIL and SSAO, SSR tile classification and half-resolution last-frame buffer, unused glow mip fast-downsampling and pre-compositing before tonemap, zero-copy ping-pong TAA with 5-tap Catmull-Rom, and wavefront and occlusion early-outs in screen-space contact shadows.
