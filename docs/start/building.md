# Building from source

Purr builds on a Mac with Xcode. You also need SCons with its `zstandard` module:

```sh
brew install pipx
pipx install scons
pipx inject scons zstandard
```

Then, from the repository:

```sh
./build.sh            # the editor
./build.sh templates  # the macOS export templates
./build.sh all        # both
./build.sh tvos       # the Apple TV export templates
```

The binaries end up in `godot/bin/`. `build.sh` applies Purr's patches to the Godot source for the build and removes them afterwards, so `godot/` always matches the Godot release.

The editor uses Metal. To build the Vulkan renderer as well, install the Vulkan SDK first with `support/install-vulkan-sdk-macos.sh`.

## Optional SDK headers

To compile the platform integrations, unpack the SDKs privately under the ignored `sdk/` directory. `UPSTREAM.txt` records the versions tested with this source. The packages you build with determine the minimum versions for your users. Editors and templates load runtimes dynamically. Game developers choose their SDK directories separately in Editor Settings for running and exporting games.

- [Steamworks](https://partner.steamgames.com/downloads/list) needs `sdk/steamworks/public/steam/` and `sdk/steamworks/Readme.txt` from the same archive. Without these headers, disable GodotSteam with `module_godotsteam_enabled=no` as `build.sh` does.
- [Epic Online Services](https://dev.epicgames.com/portal/) uses `sdk/eos/desktop/Include/`, `sdk/eos/android/Include/` or `sdk/eos/ios/Bin/IOS/EOSSDK.xcframework/`. Each directory under `sdk/eos/` corresponds to the package's inner `SDK` directory. Without matching headers the API reports unavailable. Build the editor with desktop headers and each template with its target's headers.
- Android’s Gradle build produces one `purr_*.aar` per feature. Install them all next to `android_source.zip`. Each Gradle export selects the configured plugins. Build both 64-bit targets with `ANDROID_ARCHS="arm64 x86_64" ./build.sh android`. Use JDK 17 and Python 3.10 or newer. Set `PYTHON` if the system Python is too old. The EOS adapter loads Epic's separate AAR only in enabled exports.

The release workflow writes each target's minimums to `purr_sdks_<platform>.cfg` next to its templates. For custom builds, run `python3 modules/purr/sdk_versions.py macos godot/bin` with the same private SDKs present and copy the file alongside the template. Substitute `windows`, `linux`, `android` or `ios` as needed. An empty entry indicates the build lacks that integration. Without this file the editor uses its own build information, falling back to the desktop EOS version when it has no mobile version for the target.

Run `purr --headless --path samples/platform_sdks -s test.gd` without SDK paths to check fallback behaviour. With desktop Epic headers and an EOS-enabled macOS or Linux editor, run `python3 modules/purr/tests/loopback.py` for a simulated lobby and packet tests.

## Windows

The release workflow builds Windows on GitHub's Windows runners with Visual Studio. To build for Windows on a Mac, install mingw-w64 (`brew install mingw-w64`) and run SCons from `godot/` with `platform=windows use_mingw=yes`, after applying the patches the same way `build.sh` does.
