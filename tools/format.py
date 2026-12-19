#!/usr/bin/env python3
"""Run Project Mu / TianoCore Uncrustify on workspace C/C++ files."""

import argparse
import os
import subprocess
import sys

EXTENSIONS = {".h", ".hpp", ".c", ".cc", ".cpp"}
PRUNED_DIRS = {".git", ".cache", "output", "genhtml"}


def find_source_files(root):
    files = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(
            d for d in dirnames
            if d not in PRUNED_DIRS and not d.startswith("bazel-")
        )
        for filename in sorted(filenames):
            if os.path.splitext(filename)[1] in EXTENSIONS:
                files.append(os.path.join(dirpath, filename))
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--uncrustify", required=True, help="Path to uncrustify binary")
    parser.add_argument("--config", required=True, help="Path to uncrustify config file")
    parser.add_argument("--check", action="store_true", help="Check formatting without modifying files")
    parser.add_argument("files", nargs="*", help="Optional files to format/check")
    args = parser.parse_args()

    # Resolve runfiles paths before changing directory.
    uncrustify_bin = os.path.abspath(args.uncrustify)
    config_path = os.path.abspath(args.config)

    workspace_root = os.environ.get(
        "BUILD_WORKSPACE_DIRECTORY",
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    )
    working_dir = os.environ.get("BUILD_WORKING_DIRECTORY", workspace_root)

    if args.files:
        targets = [
            f if os.path.isabs(f) else os.path.abspath(os.path.join(working_dir, f))
            for f in args.files
        ]
    else:
        targets = find_source_files(workspace_root)

    if not targets:
        return 0

    cmd = [uncrustify_bin, "-c", config_path]
    if args.check:
        cmd.append("--check")
    else:
        cmd.extend(["--replace", "--no-backup"])
    cmd.extend(targets)

    result = subprocess.run(cmd, cwd=workspace_root)
    return result.returncode


if __name__ == "__main__":
    sys.exit(main())
