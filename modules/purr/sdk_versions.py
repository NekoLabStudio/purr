"""Capture the SDK minimums of each target from the packages used to build it."""
from pathlib import Path
import re
import sys


def versions(sdk, platform):
    mobile = platform in ("android", "ios")
    steam = ""
    eos = ""
    if not mobile and (sdk / "steamworks/public/steam/steam_api.h").is_file():
        # Valve's public headers don't expose the package version.
        readme = (sdk / "steamworks/Readme.txt").read_text(encoding="latin1")
        match = re.search(r"^v(\d+\.\d+[a-z]?)\s", readme, re.M)
        if not match:
            raise ValueError("Cannot determine the Steamworks version from Readme.txt")
        steam = match[1]
    root = sdk / "eos" / (platform if mobile else "desktop")
    headers = root / ("Bin/IOS/EOSSDK.xcframework/ios-arm64/EOSSDK.framework/Headers" if platform == "ios" else "Include")
    if (headers / "eos_sdk.h").is_file():
        text = (headers / "eos_version.h").read_text()
        parts = dict(re.findall(r"^#define\s+EOS_(\w+)_VERSION\s+(\d+)\b", text, re.M))
        eos = ".".join(parts[key] for key in ("MAJOR", "MINOR", "PATCH", "HOTFIX"))
    return steam, eos


if __name__ == "__main__":
    platform, destination = sys.argv[1:]
    steam, eos = versions(Path(__file__).resolve().parents[2] / "sdk", platform)
    path = Path(destination) / f"purr_sdks_{platform}.cfg"
    path.write_text(f'[minimum]\nsteam="{steam}"\neos="{eos}"\n', encoding="utf-8")
