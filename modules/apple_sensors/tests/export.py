"""Check Apple device binaries without provisioning, permission prompts or uploads.

Run on macOS with PURR_EDITOR and PURR_TEMPLATES set to matching local builds.
"""
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

editor = Path(os.environ["PURR_EDITOR"]).resolve()
templates = Path(os.environ["PURR_TEMPLATES"]).resolve()
root = Path(__file__).resolve().parents[3]


def run(*args):
    subprocess.run(args, check=True)


def check(work, platform, location, health):
    name = f"{platform}-location{int(location)}-health{int(health)}"
    game = work / "sample"
    out = work / name
    out.mkdir()
    (game / "project.godot").write_text(f"""config_version=5
[application]
config/name="Sensor export test"
config/icon="res://icon.svg"
run/main_scene="res://main.tscn"
[rendering]
renderer/rendering_method="forward_plus"
textures/vram_compression/import_etc2_astc=true
[health]
enabled={str(health).lower()}
read_description="Read steps for the activity sample."
write_enabled={str(health).lower()}
write_description="Save workouts from the activity sample."
[location]
enabled={str(location).lower()}
usage_description="Show the current position in the sample."
""")
    (game / "export_presets.cfg").write_text(f"""[preset.0]
name="{platform}"
platform="{platform}"
export_filter="all_resources"
include_filter=""
exclude_filter=""
[preset.0.options]
custom_template/release="{templates}/godot_{platform.lower()}.zip"
custom_template/debug="{templates}/godot_{platform.lower()}.zip"
application/export_project_only=true
application/app_store_team_id="TESTTEAM01"
application/bundle_identifier="org.example.sensorcheck"
application/short_version="1.0.0"
application/version="1"
modules/camera=false
""")
    run(editor, "--headless", "--path", game, "--export-debug", platform, out / "Probe.zip")
    run("xcodebuild", "-quiet", "-project", out / "Probe.xcodeproj", "-scheme", "Probe",
        "-configuration", "Debug", "-destination", "generic/platform=" + platform,
        "-derivedDataPath", out / "derived", "CODE_SIGNING_ALLOWED=NO", "COMPILER_INDEX_STORE_ENABLE=NO", "build")
    app = next((out / "derived/Build/Products").glob("Debug-*/Probe.app"))
    info = plistlib.loads((app / "Info.plist").read_bytes())
    symbols = subprocess.check_output(["nm", "-u", app / "Probe"])
    for symbol, key, enabled in [
        (b"CLLocationManager", "NSLocationWhenInUseUsageDescription", location),
        (b"HKHealthStore", "NSHealthShareUsageDescription", health),
        (b"HKHealthStore", "NSHealthUpdateUsageDescription", health),
    ]:
        if (symbol in symbols) != enabled or bool(info.get(key)) != enabled:
            raise RuntimeError(f"{name}: unexpected {symbol!r} or {key}")
    print("PASS", name, flush=True)


with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    game = work / "sample"
    shutil.copytree(root / "samples/apple_sensors", game, ignore=shutil.ignore_patterns(".godot"))
    (game / "icon.svg").write_text('<svg xmlns="http://www.w3.org/2000/svg" width="128" height="128"><rect width="128" height="128" fill="teal"/></svg>')
    run(editor, "--headless", "--path", game, "--editor", "--import", "--quit")
    run(editor, "--headless", "--path", game, "-s", "test.gd")
    for platform in ["iOS", "tvOS"]:
        for location in [False, True]:
            for health in ([False, True] if platform == "iOS" else [False]):
                check(work, platform, location, health)
