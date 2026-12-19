#!/usr/bin/env python3
"""Boot the BoltOS GPT/FAT32 UEFI disk image in QEMU with OVMF."""

import argparse
import os
import shutil
import sys

OVMF_CANDIDATES = (
    "/opt/homebrew/share/qemu/edk2-x86_64-code.fd",
    "/usr/local/share/qemu/edk2-x86_64-code.fd",
    "/usr/share/OVMF/OVMF_CODE_4M.fd",
    "/usr/share/OVMF/OVMF_CODE.fd",
    "/usr/share/edk2/ovmf/OVMF_CODE.fd",
    "/usr/share/edk2-ovmf/x64/OVMF_CODE.4m.fd",
    "/usr/share/edk2-ovmf/x64/OVMF_CODE.fd",
    "/usr/share/qemu/OVMF.fd",
)


def resolve_qemu(qemu_arg):
    if os.path.sep in qemu_arg:
        return qemu_arg if os.path.isfile(qemu_arg) and os.access(qemu_arg, os.X_OK) else None
    return shutil.which(qemu_arg)


def resolve_ovmf(ovmf_arg, qemu_bin):
    if ovmf_arg:
        return os.path.abspath(ovmf_arg) if os.path.isfile(ovmf_arg) else None

    env_ovmf = os.environ.get("OVMF_CODE")
    if env_ovmf:
        return os.path.abspath(env_ovmf) if os.path.isfile(env_ovmf) else None

    # Check relative to the resolved qemu binary and its realpath prefix.
    prefixes = []
    for bin_path in (qemu_bin, os.path.realpath(qemu_bin)):
        bin_dir = os.path.dirname(bin_path)
        prefix = os.path.dirname(bin_dir)
        if prefix and prefix not in prefixes:
            prefixes.append(prefix)

    for prefix in prefixes:
        candidate = os.path.join(prefix, "share", "qemu", "edk2-x86_64-code.fd")
        if os.path.isfile(candidate):
            return candidate

    for candidate in OVMF_CANDIDATES:
        if os.path.isfile(candidate):
            return candidate

    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--disk",
        required=True,
        help="Path to the bootable raw disk image",
    )
    parser.add_argument(
        "--ovmf",
        default=None,
        help="Path to OVMF UEFI code firmware (or set OVMF_CODE)",
    )
    parser.add_argument(
        "--qemu",
        default=os.environ.get("QEMU", "qemu-system-x86_64"),
        help="QEMU executable name or path (or set QEMU)",
    )
    parser.add_argument(
        "-m",
        "--memory",
        default="2G",
        help="Guest RAM size (default: 2G)",
    )
    parser.add_argument(
        "-c",
        "--cpus",
        type=int,
        default=2,
        help="Number of vCPU cores (default: 2)",
    )
    parser.add_argument(
        "--debug",
        action="store_true",
        help="Enable GDB stub on localhost:1234 and pause at startup (-s -S)",
    )
    parser.add_argument(
        "--headless",
        "--nographic",
        dest="headless",
        action="store_true",
        help="Disable graphical display (-display none)",
    )
    args, extra_args = parser.parse_known_args()

    if extra_args and extra_args[0] == "--":
        extra_args = extra_args[1:]

    disk_path = os.path.abspath(args.disk)
    if not os.path.isfile(disk_path):
        print(f"ERROR: Disk image not found: {disk_path}", file=sys.stderr)
        return 1

    qemu_bin = resolve_qemu(args.qemu)
    if not qemu_bin:
        print(
            f"ERROR: Could not find QEMU executable '{args.qemu}'. "
            "Install QEMU or pass --qemu / set QEMU.",
            file=sys.stderr,
        )
        return 1

    ovmf_path = resolve_ovmf(args.ovmf, qemu_bin)
    if not ovmf_path:
        print(
            "ERROR: Could not locate OVMF firmware image. "
            "Pass --ovmf <path> or set OVMF_CODE to its path.",
            file=sys.stderr,
        )
        return 1

    cmd = [
        qemu_bin,
        "-m",
        args.memory,
        "-smp",
        f"cores={args.cpus},threads=1,sockets=1",
        "-drive",
        f"if=pflash,format=raw,readonly=on,file={ovmf_path}",
        "-drive",
        f"file={disk_path},format=raw,if=ide,index=0,media=disk,snapshot=on",
        "-vga",
        "std",
        "-serial",
        "mon:stdio",
        "-no-reboot",
        "-no-shutdown",
    ]

    if args.headless:
        cmd.extend(["-display", "none"])

    if args.debug:
        cmd.extend(["-s", "-S"])

    cmd.extend(extra_args)

    print(f"Booting BoltOS in QEMU (OVMF: {ovmf_path})...", file=sys.stderr)
    if args.debug:
        print("Waiting for debugger on localhost:1234...", file=sys.stderr)
    sys.stdout.flush()
    sys.stderr.flush()

    os.execvp(qemu_bin, cmd)


if __name__ == "__main__":
    sys.exit(main())
