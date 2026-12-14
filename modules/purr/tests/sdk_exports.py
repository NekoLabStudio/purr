"""Exercise package detection and the macOS export preflight without either private SDK."""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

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
    put(project / "export_presets.cfg", f'''[preset.0]
name="Check"
platform="macOS"
runnable=false
export_filter="all_resources"
include_filter=""
exclude_filter=""
export_path=""
[preset.0.options]
application/bundle_identifier="org.example.sdkcheck"
custom_template/debug="{folder}/macos.zip"
custom_template/release="{folder}/macos.zip"
platforms/steam=true
platforms/epic_online_services=true
'''.encode())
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
