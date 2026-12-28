#!/usr/bin/env python3
"""Print a reviewable delta between two verified, extracted upstream releases.

Use a temporary object store to preserve binary data, directory-relative
paths, file modes and hashes, even on a machine without an upstream clone.
Never stage anything in the developer's checkout.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def delta(old: Path, new: Path, repo=None) -> None:
    for tree in (old, new):
        if (tree / ".git").exists() or not (tree / "SConstruct").is_file() or not (tree / "version.py").is_file():
            raise ValueError(f"Expected a clean, extracted engine source directory at {tree}")
    if old.samefile(new):
        raise ValueError("Choose two different source directories")
    with tempfile.TemporaryDirectory(prefix="upstream-diff-") as scratch:
        env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        db = Path(scratch) / "objects.git"
        subprocess.run(["git", "init", "--quiet", "--bare", db], env=env, check=True)
        if repo is not None:
            # Three-way application needs the exact upstream blobs, including
            # files that have never existed unmodified in the fork's history.
            # The temporary repository still owns the index and all refs.
            objects = subprocess.check_output(
                ["git", "-C", repo, "rev-parse", "--path-format=absolute", "--git-path", "objects"],
                env=env, text=True,
            ).strip()
            env["GIT_OBJECT_DIRECTORY"] = objects
        base = ["git", "--git-dir", db, "-c", "core.autocrlf=false", "-c", "core.filemode=true"]

        def snapshot(tree: Path) -> str:
            git = [*base, "--work-tree", tree]
            subprocess.run([*git, "read-tree", "--empty"], env=env, cwd=tree, check=True)
            subprocess.run([*git, "add", "--force", "--all", "--", "."], env=env, cwd=tree, check=True)
            return subprocess.check_output([*git, "write-tree"], env=env, cwd=tree, text=True).strip()

        subprocess.run([*base, "diff-tree", "-r", "-p", "--full-index", "--binary", "--no-renames",
                        "--no-ext-diff", "--no-textconv", snapshot(old), snapshot(new)], env=env, cwd=scratch, check=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("old", type=Path)
    cli.add_argument("new", type=Path)
    cli.add_argument("--for-repo", type=Path, help="Store objects for git apply --3way in this checkout")
    args = cli.parse_args()
    delta(args.old.resolve(), args.new.resolve(), args.for_repo)
