"""Build the optional Windows x64 adapter from an extracted Party NuGet package."""
from pathlib import Path
import argparse
import subprocess
import shutil
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("package", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--compiler", default="cl")
args = parser.parse_args()
root = args.package.resolve() / "build/native"
include = root / "include"
lib = root / "lib/x64/release"
source = Path(__file__).resolve().with_name("bridge.cpp")
output = args.output.resolve()
output.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory() as temp:
    dll = Path(temp) / "purr_party.dll"
    if args.compiler == "cl":
        flags = ["/LD", "/O2", "/MT", "/std:c++17", "/I", include, "/Fe:" + str(dll)]
    else:
        flags = ["-shared", "-static", "-O2", "-std=c++17", "-I", include, "-o", dll]
    subprocess.run([args.compiler, *flags, source, lib / "PartyWin.lib"], cwd=temp, check=True)
    shutil.copy2(dll, output)
    shutil.copy2(lib / "PartyWin.dll", output)
