"""Build only Purr's Windows x64 adapter. Never stage the Party runtime."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile
from urllib.request import urlopen
from zipfile import ZipFile

VERSION = "1.10.27"
PACKAGE = "microsoft.playfab.playfabparty.cpp.windows"
SHA256 = "4033a282914e887efa71c8272069e276f7251f8bcc4286752f53ed25cd8f6c0d"


def fetch_sdk(work):
    url = f"https://api.nuget.org/v3-flatcontainer/{PACKAGE}/{VERSION}/{PACKAGE}.{VERSION}.nupkg"
    archive = work / "party.zip"
    with urlopen(url, timeout=60) as response:
        archive.write_bytes(response.read())
    if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        raise ValueError("Unexpected PlayFab Party NuGet package checksum")
    with ZipFile(archive) as package:
        for name in ("include/Party_c.h", "include/PartyTypes.h", "lib/x64/release/PartyWin.lib"):
            package.extract("build/native/" + name, work)
    return work


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("package", type=Path, nargs="?", help="Extracted NuGet package. Omit to download the pinned SDK.")
parser.add_argument("output", type=Path)
parser.add_argument("--compiler", default="cl")
args = parser.parse_args()
source = Path(__file__).resolve().with_name("bridge.cpp")
output = args.output.resolve()
output.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory() as temp:
    work = Path(temp)
    root = (args.package.resolve() if args.package else fetch_sdk(work)) / "build/native"
    include = root / "include"
    dll = work / "purr_party.dll"
    if args.compiler == "cl":
        flags = ["/LD", "/O2", "/MT", "/std:c++17", "/I", include, "/Fe:" + str(dll)]
    else:
        flags = ["-shared", "-static", "-O2", "-std=c++17", "-I", include, "-o", dll]
    subprocess.run([args.compiler, *flags, source, root / "lib/x64/release/PartyWin.lib"], cwd=temp, check=True)
    shutil.copy2(dll, output)
