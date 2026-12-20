"""Export the TV sample with a self-contained editor and freshly built Android templates.

Set ANDROID_HOME and JAVA_HOME. Pass the locally built editor and one of
plain, games, billing, enabled, release, bundle. No account or signing needed.
Use --eos with the Android SDK under sdk/eos/android to inspect Epic packaging too.
"""
import argparse
import io
import os
from pathlib import Path
import re
import runpy
import shutil
import struct
import subprocess
import tempfile
import zipfile
import zlib

from bundle_size import build_splits, measure


ROOT = Path(__file__).resolve().parents[3]
BIN = ROOT / "godot/bin"
PLUGINS = {
    "games": "PlayGamesPlugin",
    "billing": "GooglePlayStorePlugin",
    "assets": "AssetsPlugin",
    "pc_input": "InputPlugin",
    "reviews": "ReviewsPlugin",
    "updates": "UpdatesPlugin",
    "referrer": "ReferrerPlugin",
    "integrity": "IntegrityPlugin",
}


# Check the SDK entry points in unminified DEX too. An absent plugin alone
# cannot prove that the Gradle dependency was excluded.
SDK_CLASSES = {
    "games": b"Lcom/google/android/gms/games/PlayGames;",
    "billing": b"Lcom/android/billingclient/api/BillingClient;",
    "assets": b"Lcom/google/android/play/core/assetpacks/AssetPackManager;",
    "reviews": b"Lcom/google/android/play/core/review/ReviewManager;",
    "updates": b"Lcom/google/android/play/core/appupdate/AppUpdateManager;",
    "integrity": b"Lcom/google/android/play/core/integrity/StandardIntegrityManager;",
    "referrer": b"Lcom/android/installreferrer/api/InstallReferrerClient;",
    "pc_input": b"Lcom/google/android/libraries/play/games/inputmapping/InputMappingClient;",
}


def template_version():
    version = runpy.run_path(str(ROOT / "godot/version.py"))
    numbers = [version["major"], version["minor"]]
    if version["patch"]:
        numbers.append(version["patch"])
    status = re.search(r"^status: (\S+)", (ROOT / "UPSTREAM.txt").read_text(), re.M).group(1)
    engine = ".".join(map(str, numbers)) + "." + status
    return engine + ".purr-" + (ROOT / "VERSION.txt").read_text().strip()


def banner():
    # A minimal solid colour PNG for testing the banner resource in a clean checkout.
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", 320, 180, 8, 2, 0, 0, 0)
    pixels = (b"\0" + b"\x44\x66\x88" * 320) * 180
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b"")


def check_alignment(data, name):
    # Android 64-bit LOAD segments must be compatible with 16 KiB page sizes.
    assert data[:6] == b"\x7fELF\x02\x01", name
    offset, = struct.unpack_from("<Q", data, 32)
    stride, count = struct.unpack_from("<HH", data, 54)
    loads = []
    for index in range(count):
        segment = offset + index * stride
        kind, = struct.unpack_from("<I", data, segment)
        if kind == 1:
            alignment, = struct.unpack_from("<Q", data, segment + 48)
            loads.append(alignment)
    assert loads and min(loads) >= 16384, (name, loads)


def check(folder, executable, mode, pc, bundletool, all_abis=False, repeat=False, eos=False):
    pc = pc or all_abis
    abis = ["arm64-v8a"]
    if pc:
        abis.append("x86_64")
    if all_abis:
        abis.extend(["armeabi-v7a", "x86"])
    editor = folder / "purr"
    shutil.copy2(executable, editor)
    (folder / "._sc_").touch()
    project = folder / "project"
    project.mkdir()
    for source in (ROOT / "samples/android_tv").iterdir():
        if source.is_file():
            shutil.copy2(source, project)
    shutil.copy2(ROOT / "branding/app_icon.png", project / "icon.png")
    (project / "banner.png").write_bytes(banner())
    data = folder / "editor_data"
    templates = data / "export_templates" / template_version()
    templates.mkdir(parents=True)
    for pattern in ("android_*.apk", "purr_*.aar", "android_source.zip"):
        for source in BIN.glob(pattern):
            (templates / source.name).symlink_to(source)

    def run(*args):
        subprocess.run([editor, "--headless", "--path", project, *args], check=True, timeout=800)

    bundle = mode == "bundle"
    release = bundle or mode == "release"
    active = {mode} if mode in ("games", "billing") else set(PLUGINS)
    if not pc:
        active.discard("pc_input")
    config = project / "project.godot"
    text = config.read_text().replace("[application]", '[application]\nconfig/icon="res://icon.png"')
    if eos:
        versions = runpy.run_path(str(ROOT / "modules/purr/sdk_versions.py"))["versions"]
        minimum = versions(ROOT / "sdk", "android")[1]
        assert minimum and not all_abis, "EOS needs sdk/eos/android and 64-bit architectures"
        os.environ["EOS_ANDROID_SDK_PATH"] = str(ROOT / "sdk/eos/android")
        (templates / "purr_sdks_android.cfg").write_text(f'[minimum]\neos="{minimum}"\n')
        text += '\n[epic_online_services]\nclient_id="SampleClient123"\n'
    if "games" in active:
        text += '\n[play_games]\napp_id="123456789012"\n'
    text += "\n[google_play]\n"
    for key in sorted(active - {"games"}):
        text += key + "=true\n"
    config.write_text(text)
    packs = {"levels": "on-demand", "music": "fast-follow", "intro": "install-time"} if bundle else {}
    entries = ", ".join(f'"{name}:{delivery}:res://{name}.pck"' for name, delivery in packs.items())
    (project / "export_presets.cfg").write_text(f'''[preset.0]
name="Android"
platform="Android"
runnable=false
export_filter="all_resources"
include_filter=""
exclude_filter="*.pck"
export_path=""
[preset.0.options]
platforms/epic_online_services={str(eos).lower()}
gradle_build/use_gradle_build=true
gradle_build/export_format={int(bundle)}
gradle_build/minification={str(release).lower()}
architectures/armeabi-v7a={str(all_abis).lower()}
architectures/arm64-v8a=true
architectures/x86={str(all_abis).lower()}
architectures/x86_64={str(pc).lower()}
package/unique_name="org.example.purrsmoke"
package/signed=false
package/show_in_android_tv=true
package/tv_resolution=1080
package/tv_low_latency=true
package/tv_banner="res://banner.png"
package/tv_only={str(mode == "release").lower()}
google_play/exclude={str(mode == "plain").lower()}
google_play/asset_packs=PackedStringArray({entries})
''')
    run("--editor", "--quit-after", "120")
    settings = next(data.glob("editor_settings*.tres"))
    text = settings.read_text()
    for key, variable in (("android_sdk_path", "ANDROID_HOME"), ("java_sdk_path", "JAVA_HOME")):
        setting = "export/android/" + key
        text = "\n".join(line for line in text.splitlines() if not line.startswith(setting + " ="))
        text += f'\n{setting} = "{os.environ[variable]}"\n'
    settings.write_text(text)

    if bundle:
        run("-s", "build_pack.gd")
        shutil.copy2(project / "levels.pck", folder / "pack.pck")
        for name in packs:
            shutil.copy2(folder / "pack.pck", project / (name + ".pck"))
        variants = {}
        for format_name in ("astc", "etc2", "s3tc"):
            run("-s", "build_pack.gd", "--", format_name)
            variants[format_name] = (project / f"levels.{format_name}.pck").read_bytes()
        assert len(set(variants.values())) == 3
    out = folder / ("game.aab" if bundle else "game.apk")

    def reject_export(expected):
        rejected = folder / "rejected.apk"
        result = subprocess.run([editor, "--headless", "--path", project, "--export-debug", "Android", rejected],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
        assert result.returncode and expected in result.stdout and not rejected.exists(), result.stdout
        assert "Starting gradle build" not in result.stdout, result.stdout
        print("PASS rejected", expected)

    if mode == "billing":
        plugin = templates / "purr_billing.aar"
        plugin.unlink()  # Only the link in the temporary editor.
        reject_export("Missing or incompatible Android plugin")
        # An otherwise valid Android library without the snapshot protocol.
        plugin.symlink_to(BIN / "purr_device.aar")
        reject_export("Missing or incompatible Android plugin")
        plugin.unlink()
        plugin.symlink_to(BIN / plugin.name)
    run("--export-release" if release else "--export-debug", "Android", out)
    source = "release" if release else "debug"
    generated = (project / "android/build/src" / source / "AndroidManifest.xml").read_text()
    assert "android.intent.category.LEANBACK_LAUNCHER" in generated
    assert "studio.nekolab.purr.TV_HEIGHT" in generated and "studio.nekolab.purr.TV_LOW_LATENCY" in generated
    assert ("com.google.android.gms.games.APP_ID" in generated) == ("games" in active and mode != "plain")
    with zipfile.ZipFile(out) as archive:
        files = archive.namelist()
        for name in packs:
            directory = "textures/" if name == "levels" else ""
            assert archive.read(f"{name}/assets/{directory}{name}.pck") == (folder / "pack.pck").read_bytes()
        packaged = {name.split("/")[-2] for name in files if name.endswith("/libgodot_android.so")}
        assert packaged == set(abis), packaged
        for path in files:
            if path.endswith(".so") and ("/arm64-v8a/" in path or "/x86_64/" in path):
                check_alignment(archive.read(path), path)
        dex = b"".join(archive.read(n) for n in files if n.endswith(".dex"))
        eos_abis = {path.split("/")[-2] for path in files if path.endswith("/libEOSSDK.so")}
        assert eos_abis == (set(abis) if eos else set()), eos_abis
        if not release:
            assert (b"studio/nekolab/purr/eos/EOSPlugin" in dex) == eos
        for feature, plugin in PLUGINS.items():
            assert (plugin.encode() in dex) == (feature in active and mode != "plain"), feature
        assert b"AndroidDeviceInfo" in dex
        if not release:
            for feature, descriptor in SDK_CLASSES.items():
                assert (descriptor in dex) == (feature in active and mode != "plain"), descriptor
        if bundle:
            assert any("purr_banner" in name for name in files)
            for fmt, content in variants.items():
                assert archive.read(f"levels/assets/textures#tcf_{fmt}/levels.pck") == content
    if bundle and bundletool:
        splits = folder / "game.apks"
        build_splits(bundletool, out, splits)
        assert measure(bundletool, splits) > 0
        delivered = set()
        with zipfile.ZipFile(splits) as archive:
            # Purr must be able to mount a PCK at the offset Play supplies for an install-time pack.
            split = archive.read("asset-slices/intro-master.apk")
            with zipfile.ZipFile(io.BytesIO(split)) as apk:
                entry = apk.getinfo("assets/intro.pck")
                assert entry.compress_type == zipfile.ZIP_STORED
                # Name and extra field lengths in the local ZIP header may differ from the directory.
                lengths = struct.unpack_from("<HH", split, entry.header_offset + 26)
                offset = entry.header_offset + 30 + sum(lengths)
                assert split[offset:offset + entry.file_size] == (folder / "pack.pck").read_bytes()
            install_apk = folder / "intro.apk"
            install_apk.write_bytes(split)
            run("-s", "check_split.gd", "--", install_apk, str(offset))
            for path in archive.namelist():
                if path.startswith("asset-slices/levels-") and path.endswith(".apk"):
                    with zipfile.ZipFile(io.BytesIO(archive.read(path))) as apk:
                        if "assets/textures/levels.pck" in apk.namelist():
                            delivered.add(apk.read("assets/textures/levels.pck"))
        assert delivered == {*variants.values(), (folder / "pack.pck").read_bytes()}, len(delivered)
    if not bundle:
        tools = Path(os.environ["ANDROID_HOME"]) / "build-tools" / "36.1.0"
        subprocess.run([tools / "zipalign", "-c", "-P", "16", "4", out], check=True)
        manifest = subprocess.check_output([tools / "aapt2", "dump", "badging", out], text=True)
        assert ("com.android.vending.BILLING" in manifest) == ("billing" in active and mode != "plain")
        # Release APKs may shorten resource paths. Follow the actual banner reference.
        match = re.search(r"banner='([^']+)'", manifest)
        assert match and match.group(1) in files, manifest
        assert "android.software.leanback" in manifest
        if mode == "release":
            assert "uses-feature: name='android.software.leanback'" in manifest, manifest
        assert "uses-feature-not-required: name='android.hardware.touchscreen'" in manifest
    if mode == "billing":
        build = project / "android/build"
        marker = build / "purr-pack.gradle"
        backup = marker.with_suffix(".backup")
        marker.rename(backup)
        reject_export("Reinstall the Android build template")
        backup.rename(marker)
        config_file = build / "purr-export.json"
        config_file.unlink()
        config_file.mkdir()
        reject_export("Could not write Android export configuration")
    if repeat and bundle:
        for fmt in variants:
            (project / f"levels.{fmt}.pck").unlink()
        run("--export-release", "Android", out)
        with zipfile.ZipFile(out) as archive:
            levels = [path for path in archive.namelist() if path.startswith("levels/assets/")]
            assert levels == ["levels/assets/levels.pck"], levels
            assert archive.read(levels[0]) == (folder / "pack.pck").read_bytes()
    print("PASS", mode)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    parser.add_argument("mode", choices=["plain", "games", "billing", "enabled", "release", "bundle"])
    parser.add_argument("--pc", action="store_true", help="Also require x86_64 and the Input SDK")
    parser.add_argument("--eos", action="store_true", help="Include the local Epic Online Services SDK")
    parser.add_argument("--all-abis", action="store_true", help="Require all four architectures and the Input SDK")
    parser.add_argument("--bundletool", help="Validate the AAB, measure downloads and check texture splits")
    parser.add_argument("--repeat", action="store_true", help="Re-export the same bundle after removing texture variants")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="purr-android-") as tmp:
        check(Path(tmp), args.editor, args.mode, args.pc, args.bundletool, args.all_abis, args.repeat, args.eos)
