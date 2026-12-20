"""Check SDK detection, preflight and exported desktop files without private SDKs."""
import itertools
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import zipfile

versions = runpy.run_path(str(Path(__file__).resolve().parents[1] / "sdk_versions.py"))["versions"]
editor = sys.argv[1] if len(sys.argv) > 1 else "purr"


def put(path, data=b"placeholder"):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def eos_header(version):
    keys = ("MAJOR", "MINOR", "PATCH", "HOTFIX")
    return "".join(f"#define EOS_{key}_VERSION\t{n}\n" for key, n in zip(keys, version.split("."))).encode()


with tempfile.TemporaryDirectory() as temp:
    folder = Path(temp)
    # Synthetic package metadata. No private headers, libraries or accounts are needed.
    steam = folder / "steamworks"
    put(steam / "public/steam/steam_api.h")
    put(steam / "Readme.txt", b"Copyright \xa9\r\nv1.65a first\r\nv1.64 previous\r\n")
    for target, version in [("desktop", "1.20.1.2"), ("android", "1.21.0.0"), ("ios", "1.22.3.4")]:
        headers = folder / "eos" / target / ("Include" if target != "ios" else
                "Bin/IOS/EOSSDK.xcframework/ios-arm64/EOSSDK.framework/Headers")
        put(headers / "eos_sdk.h")
        put(headers / "eos_version.h", eos_header(version))
        assert versions(folder, target) == ("1.65a" if target == "desktop" else "", version)
    assert versions(folder / "absent", "desktop") == ("", "")

    project = folder / "project"
    put(project / "project.godot", b'config_version=5\n[application]\nconfig/name="SDK validation"\n')
    def preset(platform, template, use_steam, use_eos, use_party=False):
        name = "Windows Desktop" if platform == "Windows" else platform
        arch = "universal" if platform == "macOS" else "x86_64"
        (project / "export_presets.cfg").write_text(f'''[preset.0]
name="Check"
platform="{name}"
runnable=false
export_filter="all_resources"
include_filter=""
exclude_filter=""
export_path=""
[preset.0.options]
application/bundle_identifier="org.example.sdkcheck"
custom_template/debug="{folder / template}"
custom_template/release="{folder / template}"
codesign/codesign=0
application/modify_resources=false
binary_format/architecture="{arch}"
platforms/playfab_party={str(use_party).lower()}
platforms/steam={str(use_steam).lower()}
platforms/epic_online_services={str(use_eos).lower()}
''')

    preset("macOS", "macos.zip", True, True)
    put(steam / "redistributable_bin/osx/libsteam_api.dylib")
    packages = folder / "packages"
    for package, version in [("old", "1.9.0.0"), ("new", "1.20.1.10")]:
        sdk = packages / f"EOS-SDK-{package}" / "SDK"
        put(sdk / "Bin/libEOSSDK-Mac-Shipping.dylib")
        put(sdk / "Include/eos_version.h", eos_header(version))

    # Keep at least one required option invalid. The template itself needn't exist.
    def check(steam_min, eos_min):
        put(folder / "purr_sdks_macos.cfg", f'[minimum]\nsteam="{steam_min}"\neos="{eos_min}"\n'.encode())
        result = subprocess.run([editor, "--headless", "--path", project, "--export-debug", "Check", folder / "Test.app"],
                                env={**os.environ, "STEAMWORKS_SDK_PATH": str(steam), "EOS_SDK_PATH": str(packages)},
                                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
        assert result.returncode and "Cannot export project" in result.stdout, result.stdout
        return result.stdout

    errors = check("1.66", "1.20.1.2")
    assert "Found Steamworks 1.65a" in errors and "1.66 or newer" in errors and "Found EOS" not in errors, errors
    errors = check("1.65", "1.20.1.11")
    assert "Found EOS 1.20.1.10" in errors and "1.20.1.11 or newer" in errors and "Found Steamworks" not in errors, errors
    errors = check("", "")
    assert "no Steamworks support" in errors and "no EOS support" in errors, errors
    print("SDK build and export version checks passed")

    # Run the actual exporters with minimal templates. Distinct bytes let us
    # check both the selected SDK and the destination, even on a CI editor
    # built without either SDK.
    bundle = Path(__file__).resolve().parents[3] / "godot/misc/dist/macos_template.app"
    with zipfile.ZipFile(folder / "macos.zip", "w") as archive:
        for path in bundle.rglob("*"):
            if path.is_file():
                archive.write(path, path.relative_to(bundle.parent))
        for mode in ("debug", "release"):
            archive.writestr(f"macos_template.app/Contents/MacOS/godot_macos_{mode}.universal", b"test")
    # The PC exporters check the machine type in the PE or ELF header.
    put(folder / "windows.exe", b"MZ".ljust(60, b"\0") + b"\x40\0\0\0PE\0\0\x64\x86")
    put(folder / "linux.x86_64", b"\x7fELF".ljust(18, b"\0") + b"\x3e\0")
    (project / "main.tscn").write_text('[gd_scene format=3]\n[node name="Test" type="Node"]\n')
    eos = packages / "EOS-SDK-new/SDK/Bin"
    for platform, template, output, steam_path, eos_name in [
        ("macOS", "macos.zip", "Test.app", "osx/libsteam_api.dylib", "libEOSSDK-Mac-Shipping.dylib"),
        ("Windows", "windows.exe", "Test.exe", "win64/steam_api64.dll", "EOSSDK-Win64-Shipping.dll"),
        ("Linux", "linux.x86_64", "Test.x86_64", "linux64/libsteam_api.so", "libEOSSDK-Linux-Shipping.so"),
    ]:
        put(folder / f"purr_sdks_{platform.lower()}.cfg", b'[minimum]\nsteam="1.65"\neos="1.20.1.2"\n')
        steam_lib = steam / "redistributable_bin" / steam_path
        eos_libs = [eos / eos_name]
        if platform == "Windows":
            eos_libs.append(eos / "x64/xaudio2_9redist.dll")
        party = folder / "party"
        party_libs = [folder / "purr_party.dll", party / "build/native/lib/x64/release/PartyWin.dll"] if platform == "Windows" else []
        if party_libs:
            # A stale adapter in the SDK must never override the template's.
            put(party / "purr_party.dll", b"wrong adapter")
            put(party_libs[0], b"template adapter")
            preset(platform, template, False, False, True)
            missing = subprocess.run([editor, "--headless", "--path", project, "--export-debug", "Check", folder / output],
                                     env={**os.environ, "PLAYFAB_PARTY_PATH": str(party)},
                                     text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
            assert missing.returncode and "PartyWin.dll" in missing.stdout, missing.stdout
        for lib in [steam_lib, *eos_libs, *party_libs]:
            put(lib, f"test {lib.name}".encode())
        for use_steam, use_eos, use_party in itertools.product([True, False], [True, False], [True, False] if party_libs else [False]):
            directory = folder / f"{platform}-{use_steam}-{use_eos}-{use_party}"
            directory.mkdir()
            preset(platform, template, use_steam, use_eos, use_party)
            mode = "release" if use_steam and use_eos else "debug"
            result = subprocess.run([editor, "--headless", "--path", project, "--export-" + mode, "Check", directory / output],
                                    env={**os.environ, "PLAYFAB_PARTY_PATH": str(party), "STEAMWORKS_SDK_PATH": str(steam), "EOS_SDK_PATH": str(packages)},
                                    text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
            assert not result.returncode and (directory / output).exists(), result.stdout
            destination = directory / output / "Contents/MacOS" if platform == "macOS" else directory
            for lib in [steam_lib, *eos_libs, *party_libs]:
                enabled = use_party if lib in party_libs else use_steam if lib == steam_lib else use_eos
                exported = list(directory.rglob(lib.name))
                assert exported == ([destination / lib.name] if enabled else []), (directory.name, lib.name, exported, result.stdout)
                if enabled:
                    assert exported[0].read_bytes() == lib.read_bytes(), exported
        print("PASS", platform, "optional library packaging")
