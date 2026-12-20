"""Check Apple native sources after building the macOS editor, without signing."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
os.chdir(root)
modules = "app_links app_store apple_input apple_services apple_sign_in apple_sensors apple_system apple_transfers game_center icloud nearby notifications share_play".split()
targets = {
    "arm64-apple-macos13": "macosx",
    "x86_64-apple-macos11": "macosx",
    "arm64-apple-ios15": "iphoneos",
    "arm64-apple-ios15-simulator": "iphonesimulator",
    "arm64-apple-tvos26": "appletvos",
    "arm64-apple-tvos26-simulator": "appletvsimulator",
    "arm64-apple-xros26": "xros",
}
clang = subprocess.check_output(["xcrun", "--find", "clang++"], text=True).strip()
swift = subprocess.check_output(["xcrun", "--find", "swiftc"], text=True).strip()


def check(command):
    subprocess.run(command, check=True)


def verify(target, sdk, pool):
    sysroot = subprocess.check_output(["xcrun", "--sdk", sdk, "--show-sdk-path"], text=True).strip()
    platform = "macos" if sdk == "macosx" else "ios"
    flags = ["-target", target, "-isysroot", sysroot, "-std=c++17", "-fsyntax-only", "-I.", "-Igodot",
             "-Igodot/platform/" + platform, "-DUNIX_ENABLED", "-D" + platform.upper() + "_ENABLED",
             "-Werror=unguarded-availability-new", "-Wno-deprecated-declarations"]
    if sdk.startswith("appletv"):
        flags.append("-DTVOS_ENABLED")
    if sdk == "xros":
        flags.append("-DVISIONOS_ENABLED")
    swift_flags = [swift, "-swift-version", "5", "-parse-as-library", "-target", target, "-sdk", sysroot]
    with tempfile.TemporaryDirectory() as tmp:
        commands = []
        for module in modules:
            directory = Path("modules") / module
            # Compile against target-specific Swift headers, not the editor's.
            for source in directory.glob("*.swift"):
                name = "purr_" + module
                header = Path(tmp) / (name + "-Swift.gen.h")
                check(swift_flags + ["-O", "-emit-object", "-module-name", name, "-emit-objc-header-path",
                                     header, "-o", Path(tmp) / (name + ".o"), source])
            for source in directory.glob("*.mm"):
                if "-Swift.gen.h" in source.read_text():
                    source = Path(shutil.copy(source, tmp))
                commands.append([clang, *flags, "-fobjc-arc", "-fblocks", "-I" + str(directory), source])
        if platform == "ios":
            commands.append([clang, *flags, "modules/purr/purr_save_store.cpp"])
        if sdk.startswith("iphone"):
            for extra in [[], ["-D", "PURR_WIDGET", "-application-extension"]]:
                commands.append(swift_flags + extra + ["-typecheck", "modules/purr/editor/GameStatus.swift"])
        for _ in pool.map(check, commands):
            pass
        print("PASS", target, flush=True)


with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
    for target, sdk in targets.items():
        verify(target, sdk, pool)
