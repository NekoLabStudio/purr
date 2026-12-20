"""Verify exported coordinates, plugin isolation, shrinking rules and entry points."""
import io
import re
import zipfile
from pathlib import Path
from xml.etree import ElementTree

root = Path(__file__).resolve().parents[3]
android = root / "modules/play_games/android"
exporter = (root / "modules/purr/editor/purr_export_plugin.cpp").read_text()
gradle = (android / "build.gradle").read_text()
features = dict(re.findall(r"^    '([a-z_]+)': '([^']*)',", gradle, re.M))
assert len(features) == 9
seen = set()
for name, dependency in features.items():
    assert f'{{ "{name}", "{dependency}" }}' in exporter, name
    archive = android / f"build/purr/purr_{name}.aar"
    with zipfile.ZipFile(archive) as aar:
        if name == "billing":
            assert "assets/purr/billing-v2" in aar.namelist()
        app = ElementTree.fromstring(aar.read("AndroidManifest.xml")).find("application")
        metadata, = app.findall("meta-data")
        plugin = metadata.attrib["{http://schemas.android.com/apk/res/android}value"]
        path = plugin.replace(".", "/") + ".class"
        assert path not in seen
        seen.add(path)
        assert b"UsedByGodot" in aar.read("proguard.txt")
        with zipfile.ZipFile(io.BytesIO(aar.read("classes.jar"))) as classes:
            assert path in classes.namelist(), name
            for item in classes.namelist():
                data = classes.read(item)
                if name != "billing":
                    assert b"com/android/billingclient" not in data
                if name != "play_games":
                    assert b"com/google/android/gms/games/" not in data
                if name == "device":
                    assert b"com/google/android/" not in data
        print("PASS", name, plugin)
