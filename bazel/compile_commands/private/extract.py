#!/usr/bin/env python3
"""Modern zero-dependency Bazel aquery-based compile_commands.json extractor."""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from collections import OrderedDict
from typing import Callable

_CPP_EXTENSIONS = {".cc", ".cpp", ".cxx", ".C"}
_ATTACHED_PATH_PREFIXES = ("-I", "-iquote", "-isystem", "-resource-dir", "-B", "-F", "-o")
_SEPARATE_PATH_FLAGS = {"-I", "-iquote", "-isystem", "-resource-dir", "-B", "-F", "-o"}
_DROP_WITH_NEXT = {"-MF"}
_DROP_SINGLE = {"-MD"}
_DROP_PREFIXES = ("-frandom-seed=", "-fdebug-prefix-map=")


def _run_cmd(cmd: list[str], cwd: str | None = None) -> str:
    result = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if result.returncode != 0:
        raise RuntimeError(
            f"Command failed ({result.returncode}): {' '.join(cmd)}\n{result.stderr.strip()}"
        )
    return result.stdout


def _is_cpp_source(path: str) -> bool:
    _, ext = os.path.splitext(path)
    return ext in _CPP_EXTENSIONS


def _is_execroot_relative(path: str) -> bool:
    return path.startswith("external/") or path.startswith("bazel-out/")


def _absolutize_if_execroot_rel(path: str, execution_root: str, output_base: str | None = None) -> str:
    if path.startswith("external/") and output_base:
        return os.path.join(output_base, path)
    if _is_execroot_relative(path):
        return os.path.join(execution_root, path)
    return path


def _group_targets_by_flags(targets: dict[str, list[str]]) -> list[tuple[tuple[str, ...], list[str]]]:
    groups: OrderedDict[tuple[str, ...], list[str]] = OrderedDict()
    for target, flags in targets.items():
        key = tuple(flags)
        groups.setdefault(key, []).append(target)
    return list(groups.items())


def _extract_source_file(arguments: list[str]) -> str | None:
    for i in range(len(arguments) - 1):
        if arguments[i] == "-c":
            return arguments[i + 1]
    return None


def _default_xcode_sdkroot() -> str:
    try:
        return _run_cmd(["xcrun", "--sdk", "macosx", "--show-sdk-path"]).strip()
    except (FileNotFoundError, RuntimeError):
        return ""


def _default_xcode_dev_dir() -> str:
    try:
        return _run_cmd(["xcode-select", "-p"]).strip()
    except (FileNotFoundError, RuntimeError):
        return ""


def _default_xcrun_find(tool: str) -> str:
    try:
        found = _run_cmd(["xcrun", "--find", tool]).strip()
        if found:
            return found
    except (FileNotFoundError, RuntimeError):
        pass
    return shutil.which(tool) or tool


def _rewrite_compiler(
    compiler: str,
    source_file: str,
    execution_root: str,
    output_base: str,
    xcrun_find: Callable[[str], str],
) -> str:
    if compiler.endswith("external/toolchains_llvm++llvm+llvm_toolchain/bin/cc_wrapper.sh"):
        tool = "clang++" if _is_cpp_source(source_file) else "clang"
        return os.path.join(
            output_base,
            "external/toolchains_llvm++llvm+llvm_toolchain_llvm/bin",
            tool,
        )
    if compiler.endswith("/wrapped_clang_pp") or compiler == "wrapped_clang_pp":
        return xcrun_find("clang++")
    if compiler.endswith("/wrapped_clang") or compiler == "wrapped_clang":
        return xcrun_find("clang")
    return _absolutize_if_execroot_rel(compiler, execution_root, output_base)


def _expand_placeholders(
    arg: str,
    execution_root: str,
    get_sdkroot: Callable[[], str],
    get_dev_dir: Callable[[], str],
) -> str:
    if "__BAZEL_EXECUTION_ROOT__" in arg:
        arg = arg.replace("__BAZEL_EXECUTION_ROOT__", execution_root)
    if "__BAZEL_XCODE_SDKROOT__" in arg:
        sdkroot = get_sdkroot()
        if sdkroot:
            arg = arg.replace("__BAZEL_XCODE_SDKROOT__", sdkroot)
    if "__BAZEL_XCODE_DEVELOPER_DIR__" in arg:
        dev_dir = get_dev_dir()
        if dev_dir:
            arg = arg.replace("__BAZEL_XCODE_DEVELOPER_DIR__", dev_dir)
    return arg


def _normalize_action(
    action: dict,
    workspace_root: str,
    execution_root: str,
    output_base: str,
    get_sdkroot: Callable[[], str],
    get_dev_dir: Callable[[], str],
    xcrun_find: Callable[[str], str],
) -> tuple[dict | None, list[str]]:
    raw_args: list[str] = action.get("arguments", [])
    if not raw_args:
        return None, []

    src = _extract_source_file(raw_args)
    if not src or _is_execroot_relative(src):
        return None, []

    compiler = _rewrite_compiler(raw_args[0], src, execution_root, output_base, xcrun_find)
    out_args = [compiler]
    bazel_out_includes: list[str] = []

    i = 1
    while i < len(raw_args):
        arg = raw_args[i]

        if arg in _DROP_SINGLE:
            i += 1
            continue

        if arg in _DROP_WITH_NEXT:
            i += 2
            continue

        if arg == "-Xclang" and i + 1 < len(raw_args) and raw_args[i + 1] == "-fmodule-map-file-home-is-cwd":
            i += 2
            continue

        if any(arg.startswith(prefix) for prefix in _DROP_PREFIXES):
            i += 1
            continue

        if arg in _SEPARATE_PATH_FLAGS and i + 1 < len(raw_args):
            next_arg = _expand_placeholders(raw_args[i + 1], execution_root, get_sdkroot, get_dev_dir)
            rewritten = _absolutize_if_execroot_rel(next_arg, execution_root, output_base)
            if arg in ("-I", "-iquote", "-isystem") and next_arg.startswith("bazel-out/"):
                bazel_out_includes.append(rewritten)
            out_args.append(arg)
            out_args.append(rewritten)
            i += 2
            continue

        expanded = _expand_placeholders(arg, execution_root, get_sdkroot, get_dev_dir)
        rewritten = expanded
        for prefix in _ATTACHED_PATH_PREFIXES:
            if expanded.startswith(prefix) and len(expanded) > len(prefix):
                val = expanded[len(prefix) :]
                abs_val = _absolutize_if_execroot_rel(val, execution_root, output_base)
                if prefix in ("-I", "-iquote", "-isystem") and val.startswith("bazel-out/"):
                    bazel_out_includes.append(abs_val)
                rewritten = prefix + abs_val
                break

        out_args.append(rewritten)
        i += 1

    entry = {
        "directory": workspace_root,
        "file": src,
        "arguments": out_args,
    }
    return entry, bazel_out_includes


def extract_compile_commands(
    actions_by_group: list[tuple[tuple[str, ...], list[str], list[dict]]],
    workspace_root: str,
    execution_root: str,
    output_base: str | None = None,
    get_sdkroot: Callable[[], str] = _default_xcode_sdkroot,
    get_dev_dir: Callable[[], str] = _default_xcode_dev_dir,
    xcrun_find: Callable[[str], str] = _default_xcrun_find,
) -> tuple[list[dict], list[tuple[tuple[str, ...], list[str], list[str]]]]:
    resolved_output_base = output_base or execution_root
    sdk_cache: dict[str, str] = {}
    dev_cache: dict[str, str] = {}

    def cached_sdkroot() -> str:
        if "v" not in sdk_cache:
            sdk_cache["v"] = get_sdkroot()
        return sdk_cache["v"]

    def cached_dev_dir() -> str:
        if "v" not in dev_cache:
            dev_cache["v"] = get_dev_dir()
        return dev_cache["v"]

    by_file: dict[str, dict] = {}
    missing_by_group: list[tuple[tuple[str, ...], list[str], list[str]]] = []

    for flags, targets, actions in actions_by_group:
        group_includes: set[str] = set()
        for action in actions:
            entry, bazel_out_includes = _normalize_action(
                action,
                workspace_root=workspace_root,
                execution_root=execution_root,
                output_base=resolved_output_base,
                get_sdkroot=cached_sdkroot,
                get_dev_dir=cached_dev_dir,
                xcrun_find=xcrun_find,
            )
            if entry is None:
                continue
            src = entry["file"]
            if src not in by_file:
                by_file[src] = entry
                group_includes.update(bazel_out_includes)
        missing = sorted(p for p in group_includes if not os.path.exists(p))
        if missing:
            missing_by_group.append((flags, targets, missing))

    entries = [by_file[k] for k in sorted(by_file.keys())]
    return entries, missing_by_group


def _write_json_atomic(path: str, data: list[dict]) -> None:
    out_dir = os.path.dirname(os.path.abspath(path))
    os.makedirs(out_dir, exist_ok=True)
    fd, tmp_path = tempfile.mkstemp(prefix=".compile_commands.", suffix=".tmp", dir=out_dir)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=2)
            f.write("\n")
        os.replace(tmp_path, path)
    except Exception:
        if os.path.exists(tmp_path):
            os.unlink(tmp_path)
        raise


def _resolve_runfile(path: str) -> str:
    if os.path.isabs(path) or os.path.exists(path):
        return path
    runfiles_dir = os.environ.get("RUNFILES_DIR")
    if runfiles_dir:
        candidate = os.path.join(runfiles_dir, path)
        if os.path.exists(candidate):
            return candidate
    return path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    src_group = parser.add_mutually_exclusive_group(required=True)
    src_group.add_argument(
        "--targets-json",
        help="JSON dict mapping Bazel target patterns to lists of Bazel flags.",
    )
    src_group.add_argument(
        "--targets-file",
        help="Path (or rlocationpath) to a JSON file mapping target patterns to flag lists.",
    )
    parser.add_argument(
        "--output",
        default="compile_commands.json",
        help="Output path relative to workspace root (or absolute).",
    )
    parser.add_argument(
        "--bazel",
        default="bazel",
        help="Bazel executable name or path.",
    )
    parser.add_argument(
        "--no-build",
        action="store_true",
        help="Do not invoke bazel build to materialize missing bazel-out include directories.",
    )
    args = parser.parse_args(argv)

    if args.targets_file:
        with open(_resolve_runfile(args.targets_file), encoding="utf-8") as f:
            targets_map: dict[str, list[str]] = json.load(f)
    else:
        targets_map = json.loads(args.targets_json)
    workspace_root = os.environ.get("BUILD_WORKSPACE_DIRECTORY") or os.getcwd()
    execution_root = _run_cmd([args.bazel, "info", "execution_root"], cwd=workspace_root).strip()
    output_base = _run_cmd([args.bazel, "info", "output_base"], cwd=workspace_root).strip()

    actions_by_group: list[tuple[tuple[str, ...], list[str], list[dict]]] = []
    for flags, targets in _group_targets_by_flags(targets_map):
        expr = " + ".join(targets)
        aquery_cmd = [
            args.bazel,
            "aquery",
            *flags,
            "--output=jsonproto",
            f'mnemonic("CppCompile", {expr})',
        ]
        raw = _run_cmd(aquery_cmd, cwd=workspace_root)
        payload = json.loads(raw) if raw.strip() else {}
        actions_by_group.append((flags, targets, payload.get("actions", [])))

    entries, missing_by_group = extract_compile_commands(
        actions_by_group,
        workspace_root=workspace_root,
        execution_root=execution_root,
        output_base=output_base,
    )

    if not args.no_build and missing_by_group:
        for flags, targets, _missing in missing_by_group:
            build_cmd = [args.bazel, "build", *flags, *targets]
            print(f"Materializing generated headers: {' '.join(build_cmd)}", file=sys.stderr)
            subprocess.run(build_cmd, cwd=workspace_root, check=True)

    output_path = args.output if os.path.isabs(args.output) else os.path.join(workspace_root, args.output)
    _write_json_atomic(output_path, entries)
    print(f"Wrote {len(entries)} entries to {output_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
