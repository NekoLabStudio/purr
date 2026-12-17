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
| `godot/` | The source of one Godot release, exactly as published. It's never edited by hand. |
| `modules/` | Engine modules built into Purr: Purr's own, and untouched copies of third-party ones such as GodotSteam. |
| `UPSTREAM.txt` | Which release each untouched copy is, with its commit and the source archive's checksum. |
| `patches/` | Purr's changes to Godot and the third-party modules, applied in order at build time. |
| `samples/` | A small project for each module. |
| `docs/` | The documentation, published by `docs-site/build.py`. Upgrade notes are in `docs/upgrading/`. |
| `build/purr.py` | The build options every Purr build uses. |
| `branding/` | Purr's logo, splash screen and icons. |
| `VERSION.txt` | Purr's version. |

Builds apply the patches with `git apply patches/*.patch` and copy the branding over Godot's. `build.sh` takes them off again when it finishes, so `godot/` always matches the release.

## Changing a patch

1. Start on your feature branch with a clean working tree. Record the output of `git rev-parse HEAD` as `<base>`, then run `git switch -c work`.
2. `git am --3way patches/*.patch` (each patch becomes a commit)
3. Edit, add or reorder commits on `work`.
4. Delete the files in `patches/`, then run `git format-patch --zero-commit -N <base>..HEAD -o patches/`.
5. Switch back to your feature branch. Commit only the regenerated `patches/` directory. Check that the patches apply in order before deleting the work branch.

Keep one change per patch. Explain why the patch is needed and link the upstream issue or pull request where available.

## Moving to a new Godot release

1. Download the release's source archive from Godot's GitHub releases. Pre-releases are published in [godotengine/godot-builds](https://github.com/godotengine/godot-builds/releases).
2. Replace the contents of `godot/` with it, update `UPSTREAM.txt`, and commit both as one commit named after the release, like "Godot 4.8".
3. Reapply the patches on a `work` branch, fix any conflicts, drop patches upstream has made unnecessary, and regenerate them.
4. Build and test.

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
