"""Inspect generated Apple projects. No template executable, signing or Apple account required."""
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import zipfile

editor = sys.argv[1] if len(sys.argv) > 1 else "purr"
root = Path(__file__).resolve().parents[3]
source = Path("godot/misc/dist/apple_embedded_xcode")


def check(folder, platform, family, device, minimum, mode, invalid=None, disabled=False, signing=None):
    suffix = platform.lower()
    name = f"Default{platform}" if disabled else invalid or f"Check{device}{mode}"
    if signing:
        name += signing
    directory = folder / name
    directory.mkdir()
    archive = directory / "template.zip"
    with zipfile.ZipFile(archive, "w") as template:
        for path in (folder / source).rglob("*"):
            if path.is_file() and (".xcframework" not in str(path) or f".{suffix}." in str(path)):
                template.write(path, path.relative_to(folder / source))
    project = folder / "project"
    widget = 'application/widget_group="group.org.example.check"' if device == 1 else ""
    (project / "export_presets.cfg").write_text(f'''[preset.0]
name="Check"
platform="{platform}"
runnable=false
export_filter="all_resources"
include_filter=""
exclude_filter=""
export_path=""
[preset.0.options]
application/bundle_identifier="org.example.applecheck"
application/app_store_team_id="EXAMPLE123"
application/export_project_only=true
application/notifications=true
{widget}
application/storekit_configuration="res://Products.storekit"
application/handoff_types=PackedStringArray("org.example.check.level")
application/background_refresh_tasks=PackedStringArray("org.example.check.refresh")
application/background_processing_tasks=PackedStringArray("org.example.check.processing")
application/background_remote_notifications=true
application/targeted_device_family={family}
custom_template/debug="{archive}"
custom_template/release="{archive}"
entitlements/game_center=true
entitlements/push_notifications="Development"
entitlements/app_groups=PackedStringArray("group.org.example.check")
entitlements/associated_domains=PackedStringArray("applinks:example.org")
''')
    if disabled:
        options = project / "export_presets.cfg"
        lines = options.read_text().splitlines()
        options.write_text("\n".join(line for line in lines if line.startswith(("[", "name=", "platform=", "runnable=", "export_", "custom_template/",
                                                                                "application/app_store_team_id=", "application/bundle_identifier=",
                                                                                "application/export_project_only="))) + "\n")
    if invalid:
        options = project / "export_presets.cfg"
        original = options.read_text()
        if invalid == "group":
            options.write_text(original.replace('widget_group="group.org.example.check"', 'widget_group="group.org.example.wrong"'))
        if invalid == "tasks":
            options.write_text(original.replace("org.example.check.processing", "org.example.check.refresh"))
        if invalid == "bonjour":
            options.write_text(original + 'application/additional_plist_content="<key>NSBonjourServices</key><array><string>_other._tcp</string></array>"\n')
    env = {k: v for k, v in os.environ.items() if not k.startswith("GODOT_APPLE_PLATFORM_PROVISIONING_PROFILE_")}
    identity, style = "Apple Development", "Automatic"
    if signing == "debug_uuid":
        env["GODOT_APPLE_PLATFORM_PROVISIONING_PROFILE_UUID_DEBUG"] = "22222222-2222-2222-2222-222222222222"
    elif signing == "profile":
        with (project / "export_presets.cfg").open("a") as options:
            options.write('application/provisioning_profile_specifier_release="Example Profile"\n')
        identity, style = "Apple Distribution", "Manual"
    elif signing == "uuid":
        env["GODOT_APPLE_PLATFORM_PROVISIONING_PROFILE_UUID_RELEASE"] = "11111111-1111-1111-1111-111111111111"
        identity, style = "Apple Distribution", "Manual"
    elif signing == "custom":
        identity, style = "Apple Distribution: Example", "Manual"
        with (project / "export_presets.cfg").open("a") as options:
            options.write(f'application/code_sign_identity_release="{identity}"\n')
    if platform == "iOS" and mode == "release":
        # Exercise the framework copy and Xcode embedding without a private SDK.
        sdk = folder / "eos"
        framework = sdk / "Bin/IOS/EOSSDK.xcframework"
        binary = framework / "ios-arm64/EOSSDK.framework/EOSSDK"
        headers = binary.parent / "Headers"
        headers.mkdir(parents=True)
        binary.write_bytes(b"test EOS framework")
        (headers / "eos_version.h").write_text("".join(
            f"#define EOS_{key}_VERSION {value}\n" for key, value in zip(("MAJOR", "MINOR", "PATCH", "HOTFIX"), (1, 20, 1, 2))))
        (framework / "Info.plist").write_bytes(plistlib.dumps({"AvailableLibraries": [
            {"LibraryIdentifier": "ios-arm64", "LibraryPath": "EOSSDK.framework", "BinaryPath": "EOSSDK.framework/EOSSDK"}]}))
        (directory / "purr_sdks_ios.cfg").write_text('[minimum]\neos="1.20.1.2"\n')
        env["EOS_IOS_SDK_PATH"] = str(sdk)
        with (project / "export_presets.cfg").open("a") as options:
            options.write("platforms/epic_online_services=true\n")
    run = subprocess.run([editor, "--headless", "--path", project, "--export-" + mode, "Check", directory / "Check.ipa"],
                         text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120, env=env)
    if invalid:
        error = {"group": "Set Widget Group", "tasks": "once, for either", "bonjour": "_purr-game._tcp"}[invalid]
        assert run.returncode and error in run.stdout, run.stdout
        print("PASS rejected", invalid)
        return
    assert run.returncode == 0, run.stdout
    app = directory / "Check"
    pbx = (directory / "Check.xcodeproj/project.pbxproj").read_text()
    # Both the project and the app target carry Debug and Release identities.
    assert pbx.count(f'CODE_SIGN_IDENTITY = "{identity}";') == (4 if identity == "Apple Development" else 2), name
    if style == "Manual":
        assert pbx.count('CODE_SIGN_IDENTITY = "Apple Development";') == 2, name
    assert pbx.count(f'CODE_SIGN_STYLE = "{style}";') == (2 if not signing else 1), name
    if signing in ("uuid", "debug_uuid"):
        config = "DEBUG" if signing == "debug_uuid" else "RELEASE"
        uuid = env["GODOT_APPLE_PLATFORM_PROVISIONING_PROFILE_UUID_" + config]
        assert pbx.count(f'PROVISIONING_PROFILE = "{uuid}";') == 1, name
    if platform == "iOS" and mode == "release":
        copies = list(directory.rglob("EOSSDK.xcframework/ios-arm64/EOSSDK.framework/EOSSDK"))
        assert len(copies) == 1 and copies[0].read_bytes() == binary.read_bytes(), run.stdout
        assert "EOSSDK.xcframework" in pbx and "SafariServices.framework" in pbx, run.stdout
    else:
        assert "EOSSDK.xcframework" not in pbx
    info = plistlib.loads((app / "Check-Info.plist").read_bytes())
    if disabled:
        grants = plistlib.loads((app / "Check.entitlements").read_bytes())
        for key in ["PurrGameCenter", "PurrCloudContainers", "PurrWidgetGroup", "PurrNotifications",
                    "NSHealthShareUsageDescription", "NSLocationWhenInUseUsageDescription", "NSBonjourServices",
                    "NSUserActivityTypes", "NSSupportsLiveActivities", "BGTaskSchedulerPermittedIdentifiers"]:
            assert key not in info, key
        if platform == "tvOS":
            assert grants.pop("com.apple.developer.user-management") == ["runs-as-current-user-with-user-independent-keychain"]
        assert not any(key.startswith(("com.apple.developer.", "aps-environment", "com.apple.security.application-groups")) for key in grants), grants
        assert not (directory / "Local.storekit").exists()
        print("PASS", platform, "export without optional permissions, signing:", signing or "automatic")
        return
    assert info["NSGKFriendListUsageDescription"] and info["PurrGameCenter"]
    assert info["CKSharingSupported"]
    assert info["NSUserActivityTypes"] == ["org.example.check.level"]
    assert (directory / "Local.storekit").read_bytes() == (project / "Products.storekit").read_bytes(), run.stdout
    scheme = directory / "Check.xcodeproj/xcshareddata/xcschemes/Check.xcscheme"
    assert "../../Local.storekit" in scheme.read_text()
    if mode == "debug":
        assert info["NSBonjourServices"] == ["_purr-game._tcp"]
        assert info["NSLocalNetworkUsageDescription"] == "Find games."
    assert info["PurrNotifications"] and info["PurrRemoteNotifications"]
    assert {"remote-notification", "fetch", "processing"} <= set(info["UIBackgroundModes"])
    assert info["BGTaskSchedulerPermittedIdentifiers"] == ["org.example.check.refresh", "org.example.check.processing"]
    assert info["PurrCloudContainers"] == ["iCloud.org.example.extra", "iCloud.org.example.check"]
    grants = plistlib.loads((app / "Check.entitlements").read_bytes())
    assert grants.get("com.apple.developer.group-session", False) == (mode == "debug")
    if mode == "release":
        assert "NSHealthShareUsageDescription" not in info and "com.apple.developer.healthkit" not in grants
        assert "NSLocationWhenInUseUsageDescription" not in info
    else:
        assert info["NSLocationWhenInUseUsageDescription"] == "Find places & routes."
        if platform == "iOS":
            assert info["NSLocationAlwaysAndWhenInUseUsageDescription"] and "location" in info["UIBackgroundModes"]
            assert info["NSHealthShareUsageDescription"] and info["NSHealthUpdateUsageDescription"]
            assert grants["com.apple.developer.healthkit"] is True
        else:
            assert "NSHealthShareUsageDescription" not in info and "location" not in info["UIBackgroundModes"]
    if platform == "tvOS":
        assert grants["com.apple.developer.user-management"] == ["runs-as-current-user-with-user-independent-keychain"]
    else:
        assert "com.apple.developer.user-management" not in grants
    assert grants["com.apple.developer.game-center"] is True, grants
    assert grants["com.apple.developer.applesignin"] == ["Default"]
    assert grants["aps-environment"] == "development", grants
    assert grants["com.apple.developer.icloud-services"] == ["CloudKit"], grants
    assert grants["com.apple.developer.icloud-container-identifiers"] == info["PurrCloudContainers"], grants
    assert grants["com.apple.security.application-groups"] == ["group.org.example.check"], grants
    assert grants["com.apple.developer.associated-domains"] == ["applinks:example.org"], grants
    if device == 1:
        assert info["NSSupportsLiveActivities"] and info["PurrWidgetGroup"] == "group.org.example.check"
        assert "GameWidgets.appex" in pbx, run.stdout
        assert "group.org.example.check" in (directory / "GameStatus.swift").read_text()
        widget_info = plistlib.loads((directory / "GameWidgets.plist").read_bytes())
        assert widget_info["NSExtension"]["NSExtensionPointIdentifier"] == "com.apple.widgetkit-extension"
        subprocess.run(["xcodebuild", "-project", "Check.xcodeproj", "-target", "GameWidgets",
                        "-configuration", "Debug", "-sdk", "iphonesimulator", "CODE_SIGNING_ALLOWED=NO",
                        "SYMROOT=" + str(directory / "build"), "OBJROOT=" + str(directory / "obj"), "build"],
                       cwd=directory, check=True, timeout=180)
    else:
        assert "GameWidgets.appex" not in pbx
    for framework in ["GameKit", "CloudKit", "StoreKit", "Security", "CoreLocation", "UserNotifications", "AuthenticationServices", "BackgroundTasks", "Network", "GameController", "CoreHaptics"]:
        assert framework + ".framework" in pbx, framework
    assert f"DEPLOYMENT_TARGET = {minimum};" in pbx, [s for s in pbx.splitlines() if "DEPLOYMENT_TARGET" in s]
    assert f"TARGETED_DEVICE_FAMILY = {device};" in pbx.replace('"', ''), [s for s in pbx.splitlines() if "DEVICE_FAMILY" in s]
    privacy = plistlib.loads((directory / "PrivacyInfo.xcprivacy").read_bytes())
    assert any("CA92.1" in entry["NSPrivacyAccessedAPITypeReasons"] for entry in privacy["NSPrivacyAccessedAPITypes"]), privacy
    print("PASS", platform, device, mode)


with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    shutil.copytree(root / source, folder / source)
    if not (folder / source / "libgodot.tvos.debug.xcframework").exists():
        subprocess.run(["git", "apply", *root.glob("patches/0008-tvOS-*.patch")], cwd=folder, check=True)
    project = folder / "project"
    project.mkdir()
    shutil.copyfile(root / "samples/app_store/Products.storekit", project / "Products.storekit")
    shutil.copyfile(root / "branding/app_icon.png", project / "icon.png")
    (project / "main.tscn").write_text('[gd_scene format=3]\n[node name="Test" type="Node"]\n')
    (project / "project.godot").write_text('config_version=5\n[application]\nconfig/name="Check"\nconfig/icon="res://icon.png"\n[rendering]\ntextures/vram_compression/import_etc2_astc=true\nrenderer/rendering_method="mobile"\n[apple]\nsign_in_enabled=true\n[icloud]\nsharing=true\ncontainers=PackedStringArray("iCloud.org.example.extra")\ncontainer="iCloud.org.example.check"\n')
    subprocess.run([editor, "--headless", "--path", project, "--editor", "--quit-after", "120"], check=True, timeout=60)
    check(folder, "iOS", 1, 2, "15.0", "release")
    with (project / "project.godot").open("a") as settings:
        settings.write("""
[share_play]
enabled=true
[nearby]
usage_description="Find games."
[health]
enabled=true
write_enabled=true
read_description="Read activity."
write_description="Record workouts."
[location]
enabled=true
background_enabled=true
usage_description="Find places & routes."
background_description="Track routes during a walk."
""")
    check(folder, "iOS", 0, 1, "15.0", "debug")
    check(folder, "tvOS", 0, 3, "26.0", "debug")
    for test in ["group", "tasks", "bonjour"]:
        check(folder, "iOS", 0, 1, "15.0", "debug", test)
    path = project / "project.godot"
    path.write_text(path.read_text().split("[apple]")[0])
    check(folder, "iOS", 0, 1, "15.0", "debug", disabled=True)
    check(folder, "tvOS", 0, 3, "26.0", "release", disabled=True)
    for signing in ["profile", "uuid", "debug_uuid", "custom"]:
        check(folder, "tvOS", 0, 3, "26.0", "release", disabled=True, signing=signing)
