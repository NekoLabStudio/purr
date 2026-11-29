# Unreleased

<!-- unreleased-intro-start (support/prepare-release.sh drops this block at release) -->
The notes for the next release: everything below is in `main` and ships
together when the version is tagged.
<!-- unreleased-intro-end -->

## Changes to check

- Purr's online services are now [Trill](https://oss.nekolab.studio/trill/), a project of their own, with their own releases and docs; `online/` is gone from Purr's repository. This Purr speaks Trill's protocol (`X-Trill-Game`, `X-Trill-Protocol`, `X-Trill-Test`) and needs Trill 0.2.0 or later: it can't talk to Purr's old in-tree online services (`Account` emits `service_outdated`), and games built with Purr 0.3.3 can't talk to Trill. Update your instance and your games together; new instances are set up with `curl -fsSL https://oss.nekolab.studio/trill/setup.sh | sh`.
- Steam sign-in tickets for the online services are now for the identity `trill` (they were for `purr-online`).
- The online services' settings are now `trill/url` and `trill/game` (they were `online/url` and `online/game`). Move both values in Project Settings, or rename the `[online]` section of `project.godot` to `[trill]`: Purr no longer reads the old ones, so a project that keeps them plays without the online services.
