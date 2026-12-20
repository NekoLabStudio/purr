"""Check Apple export settings without a provisioning profile or developer account."""
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import zipfile

editor = sys.argv[1] if len(sys.argv) > 1 else "purr"
root = Path(__file__).resolve().parents[3]
with tempfile.TemporaryDirectory() as directory:
    folder = Path(directory)
    project = folder / "project"
    project.mkdir()
    (project / "main.tscn").write_text('[gd_scene format=3]\n[node name="Test" type="Node"]\n')
    (project / "project.godot").write_text('config_version=5\n[application]\nconfig/name="Check"\n')
    # Let the editor finish creating its documentation cache before short exports.
    subprocess.run([editor, "--headless", "--path", project, "--editor", "--quit-after", "120"], check=True,
                   timeout=60)
    template = folder / "template.zip"
    bundle = root / "godot/misc/dist/macos_template.app"
    with zipfile.ZipFile(template, "w") as archive:
        for path in bundle.rglob("*"):
            if path.is_file():
                archive.write(path, path.relative_to(bundle.parent))
        # The exporter only needs to copy the executable for this unsigned plist check.
        archive.writestr("macos_template.app/Contents/MacOS/godot_macos_debug.universal", b"test")

    def export(name, options, error=None):
        (project / "export_presets.cfg").write_text(f'''[preset.0]
name="Check"
platform="macOS"
runnable=false
export_filter="all_resources"
include_filter=""
exclude_filter=""
export_path=""
[preset.0.options]
application/bundle_identifier="org.example.applecheck"
custom_template/debug="{template}"
custom_template/release="{template}"
codesign/codesign=0
{options}
''')
        app = folder / (name + ".app")
        run = subprocess.run([editor, "--headless", "--path", project, "--export-debug", "Check", app],
                             text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        if error:
            assert run.returncode and error in run.stdout, run.stdout
            return
        assert not run.returncode, run.stdout
        data = (app / "Contents/Info.plist").read_bytes()
        assert data.count(b"NSGKFriendListUsageDescription") <= 1
        return plistlib.loads(data).get("NSGKFriendListUsageDescription")

    assert export("Disabled", "") is None
    capabilities = '''codesign/entitlements/game_center=true
codesign/entitlements/push_notifications="Development"
entitlements/associated_domains=PackedStringArray("applinks:example.org")
entitlements/app_groups=PackedStringArray("group.org.example.game")'''
    assert export("Enabled", capabilities)
    custom = 'application/additional_plist_content="<key>NSGKFriendListUsageDescription</key><string>Play together</string>"'
    assert export("Custom", capabilities + "\n" + custom) == "Play together"
    export("Invalid", 'entitlements/associated_domains=PackedStringArray("example.org")', "applinks:example.org")
    export("Conflict", capabilities + '\ncodesign/entitlements/additional="<key>com.apple.developer.game-center</key><false/>"', "com.apple.developer.game-center")
    with (project / "project.godot").open("a") as settings:
        settings.write('\n[icloud]\ncontainer="iCloud.org.example.check"\n')
    assert export("Cloud", capabilities + '\nentitlements/additional_icloud_containers=PackedStringArray("iCloud.org.example.extra")')
    export("WrongContainer", 'codesign/entitlements/additional="<key>com.apple.developer.icloud-container-identifiers</key><array><string>iCloud.org.example.check2</string></array>"', "Include iCloud.org.example.check in")
    print("PASS Apple export preflight and Game Center usage descriptions")
