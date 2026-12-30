# Contributing to Purr

Start with [Building from source](docs/start/building.md). Open a pull request against `main`. Describe changes that affect game developers in [the next release notes](docs/upgrading/next.md).

## Checking documentation

Run these commands from the repository root. Use a spare output directory because the site builder replaces its contents.

```sh
python3 docs-site/build.py --output dist/docs-site
python3 docs-site/check.py dist/docs-site
```

Add new guides to `docs_nav_groups()` in `docs-site/build.py`. Put class descriptions in the module's `doc_classes` directory. The Docs check runs on every pull request. Changes confined to guides, the docs site, module reference XML or the root README, contributor guide and third-party notices skip the platform builds.

## How the repository works

| Path | What it is |
|---|---|
| `godot/` | Editable engine sources, including the renderer. |
| `modules/` | Built-in services and third-party integrations. |
| `UPSTREAM.txt` | Import bases, source URLs and checksums. |
| `samples/` | A small project for each module. |
| `docs/` | The documentation, published by `docs-site/build.py`. Upgrade notes are in `docs/upgrading/`. |
| `build/purr.py` | The build options every Purr build uses. |
| `branding/` | Purr's logo, splash screen and icons. |
| `VERSION.txt` | Purr's version. |

## Editing Purr and integrating upstream changes

Build the checked-out sources directly. The engine includes the ordered changes from the former patch series. Use the pristine source archive recorded in `UPSTREAM.txt` as the common base. Keep branding in sync with the source resources. Do not apply the old series again.

For a targeted fix, inspect the upstream change and its dependencies, prefix the paths with `godot/` and apply the reviewed diff on an integration branch with `git apply --3way --directory=godot`. Record the upstream revision and tests in the change description.

For a release, verify the old and new source archives against their SHA-256 values, then run `python3 support/upstream-delta.py --for-repo . OLD NEW > ../upgrade.diff` with the two extracted directories. This stores the upstream objects in the repository for three-way application. It leaves the working tree, index and refs alone. Review the change list and apply it on a clean integration branch with `git apply --3way --directory=godot ../upgrade.diff`. Resolve conflicts in source. Review additions to removed subsystems separately. Update the import record only after checking an editor, templates, a 2D scene, a lit scene and both eyes on supported hardware. Keep the previous working release available throughout.

## Releasing

To release, run the Prepare release workflow with the new version (`gh workflow run prepare-release.yml -f version=X.Y.Z`). Once a member of the `purr` team approves it, it sets `VERSION.txt`, turns `next.md` into that version's upgrade notes, commits, tags `vX.Y.Z` and pushes. The tag starts the Release workflow, which builds every platform and publishes the release with the upgrade notes as its description. Releases based on a Godot pre-release are marked as pre-releases. Never change `VERSION.txt` by hand or move a published tag.

## Release credentials

Only release tags can use the `release-build` environment. Configure the following secrets there.

| Purpose | Secrets |
| --- | --- |
| Steamworks SDK archive | `STEAMWORKS_SDK_URL` |
| EOS archives for desktop, Android and iOS | `EOS_SDK_URL`, `EOS_ANDROID_SDK_URL`, `EOS_IOS_SDK_URL` |
| Developer ID Application certificate | `APPLE_CERT_P12` (base64) and `APPLE_CERT_PASSWORD` |
| App Store Connect API key with the Developer role | `APPLE_NOTARY_KEY_P8` (base64), `APPLE_NOTARY_KEY_ID` and `APPLE_NOTARY_ISSUER_ID` |

Keep SDK archives private. A missing URL disables that integration for the target. Release downloads exclude the vendor runtimes. Without signing credentials the macOS editor uses an ad hoc signature and macOS may ask for confirmation on first launch.
