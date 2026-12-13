# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## Online services

Cloudflare Workers remain the default. You can also [build a standalone server](../online/getting-started.md) with Bun. Existing games keep the same protocol.

- Before deploying an existing Worker, apply migrations `0010_portal.sql`, `0011_backups.sql` and `0012_email_budget.sql`. Use Node.js 22 or later for setup. Set `ADMIN_EMAIL` and register the owner’s passkey on the final HTTPS hostname.
- The [player website](../online/settings.md#website-access) is enabled by default with search indexing off. Players can review linked accounts, forget devices and delete their account. Website sign-in only emails players who have already linked an address in a game.
- Staff use separate passkey accounts with role-based access. Administrators can manage games, moderation, integrations, branding and the logo from the website. Web settings override deployment defaults. Disable the player website for staff-only access.
- Review [email limits](../online/email.md#delivery-limits) before rollout. All games, guest codes and the player website share a default allowance of 30 emails per hour and 100 per day.
- Schedule [encrypted backups](../online/backups.md) of player data, settings and service secrets to an S3-compatible bucket. Keep the owner’s recovery file offline. Existing Workers need the extra `7 * * * *` cron trigger alongside daily maintenance.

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
