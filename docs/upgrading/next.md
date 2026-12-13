# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## Forward+ lighting

Existing projects keep their lighting settings. Three new options are
available in Project Settings. Restart the editor after changing them.

- Enable `rendering/reflections/local_diffuse_blending` to soften changes
  in diffuse light where box-projected reflection probes overlap. Probes
  using the environment for ambient light contribute according to distance
  and edge fade. Specular reflections keep their existing priority. This
  can cost more GPU time where many probes overlap.
- Enable `rendering/shading/thin_backlight_scattering` to give thin
  materials such as leaves a broader glow when lit from behind. The
  material must use `BACKLIGHT`. Both lighting options are off by default.
- Use `rendering/global_illumination/sdfgi/geometry_mask` to choose which
  render layers contribute geometry to SDFGI. All layers contribute by
  default. For example, exclude a layer of temporary objects to keep their
  silhouettes out of the distance field. They still receive indirect light
  and cast direct shadows as before.
