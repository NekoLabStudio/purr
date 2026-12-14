"""Run with python3 modules/purr/tests/loopback.py [path-to-purr] on macOS or Linux."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[3]
source = Path(__file__).with_name("eos_loopback.cpp")
headers = root / "sdk/eos/desktop/Include"
symbols = set(re.findall(r"X\((\w+)\)", (source.parent.parent / "eos_runtime.h").read_text()))
implemented = set(re.findall(r"\bEOS_(\w+)\(", source.read_text()))

with tempfile.TemporaryDirectory() as temp:
    folder = Path(temp)
    (folder / "Bin").mkdir()
    # Fail immediately on unexpected calls. Only the test process loads these symbols.
    stubs = folder / "unused.cpp"
    stubs.write_text("#include <cstdlib>\n" + "".join(
        f'extern "C" void EOS_{name}() {{ std::abort(); }}\n' for name in sorted(symbols - implemented)
    ))
    mac = sys.platform == "darwin"
    library = "libEOSSDK-Mac-Shipping.dylib" if mac else "libEOSSDK-Linux-Shipping.so"
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-fPIC", "-dynamiclib" if mac else "-shared",
                    "-I", headers, source, stubs, "-o", folder / "Bin" / library], check=True)
    shutil.copy(source.with_name("loopback.gd"), folder)
    (folder / "project.godot").write_text('config_version=5\n[application]\nconfig/name="EOS loopback"\n[epic_online_services]\n'
        + "".join(f'{name}="test"\n' for name in ("product_id", "sandbox_id", "deployment_id", "client_id", "client_secret")))
    result = subprocess.run([sys.argv[1] if len(sys.argv) > 1 else "purr", "--headless", "--quit-after", "100",
                             "--path", temp, "-s", "loopback.gd"], env={**os.environ, "EOS_SDK_PATH": temp},
                            text=True, stdout=subprocess.PIPE, timeout=30, check=True)
    print(result.stdout)
    if "EOS loopback passed" not in result.stdout:
        sys.exit(1)
