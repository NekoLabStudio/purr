#!/usr/bin/env python3
"""Verify engine version metadata and resources without changing the checkout."""
from pathlib import Path
import ast
import re

root = Path(__file__).resolve().parents[1]
record = (root / "UPSTREAM.txt").read_text(encoding="utf-8").split("[godot]\n", 1)[1].split("\n\n", 1)[0]
upstream = dict(line.split(": ", 1) for line in record.splitlines() if ": " in line)
tree = ast.parse((root / "godot/version.py").read_text(encoding="utf-8"))
version = {
    entry.targets[0].id: entry.value.value
    for entry in tree.body
    if isinstance(entry, ast.Assign) and isinstance(entry.targets[0], ast.Name) and isinstance(entry.value, ast.Constant)
}
release = f"{version['major']}.{version['minor']}"
if version["patch"]:
    release += f".{version['patch']}"
if upstream["tag"] != f"{release}-{upstream['status']}" or version["status"] != upstream["status"]:
    raise SystemExit("Engine source and UPSTREAM.txt disagree on version or status")
if not re.fullmatch("[a-f0-9]{40}", upstream["commit"]) or not re.fullmatch("[a-f0-9]{64}", upstream["sha256"]):
    raise SystemExit("Invalid upstream commit or archive checksum")
for icon in (root / "branding").rglob("*"):
    if icon.is_file() and icon.suffix == ".svg" and icon.parent.name == "editor":
        target = root / "godot/editor/icons" / icon.name
    elif icon.name in {"app_icon.png", "splash.png"} and icon.parent.name == "branding":
        target = root / "godot/main" / icon.name
    else:
        continue
    if icon.read_bytes() != target.read_bytes():
        raise SystemExit(f"Update {target.relative_to(root)} to match {icon.relative_to(root)}")
print(f"Engine {upstream['tag']} at {upstream['commit'][:9]}. Source branding matches.")
