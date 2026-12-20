"""Measure compressed Play downloads with bundletool and optional project budgets."""
import argparse
import csv
import io
from pathlib import Path
import subprocess
import tempfile


def measure(tool, archive, modules=None):
    command = [tool, "get-size", "total", f"--apks={archive}"]
    if modules:
        command.append("--modules=" + modules)
    output = subprocess.check_output(command, text=True)
    rows = list(csv.DictReader(io.StringIO(output)))
    if not rows:
        raise ValueError("No size estimates returned by bundletool")
    minimum = min(int(row["MIN"]) for row in rows)
    maximum = max(int(row["MAX"]) for row in rows)
    print(f"{modules or 'Install'} download {minimum} to {maximum} bytes")
    return maximum


def build_splits(tool, bundle, archive):
    subprocess.run([tool, "validate", f"--bundle={bundle}"], check=True)
    subprocess.run([tool, "build-apks", f"--bundle={bundle}", f"--output={archive}"], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("--bundletool", default="bundletool", help="bundletool executable")
    parser.add_argument("--modules", help="Comma-separated module names to include in the estimate")
    parser.add_argument("--max-bytes", type=int, help="Fail if the maximum compressed download exceeds this budget")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        archive = Path(tmp) / "game.apks"
        build_splits(args.bundletool, args.bundle, archive)
        size = measure(args.bundletool, archive, args.modules)
        if args.max_bytes is not None and size > args.max_bytes:
            raise SystemExit(f"Download exceeds the budget by {size - args.max_bytes} bytes")
