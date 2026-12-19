#!/usr/bin/env bash

set -euo pipefail

# This script is a wrapper for qemu-system-x86_64 that sets up the
# UEFI environment for the VM to run in. It is called by the VSCode task
# "launch_qemu-x64" (Ctrl+Shift+B).

OVMF_CODE="${OVMF_CODE:-}"
if [[ -z "$OVMF_CODE" ]]; then
    for candidate in \
        "/opt/homebrew/share/qemu/edk2-x86_64-code.fd" \
        "/usr/local/share/qemu/edk2-x86_64-code.fd" \
        "/usr/share/OVMF/OVMF_CODE_4M.fd" \
        "/usr/share/OVMF/OVMF_CODE.fd" \
        "/usr/share/edk2/ovmf/OVMF_CODE.fd" \
        "/usr/share/qemu/OVMF.fd"; do
        if [[ -f "$candidate" ]]; then
            OVMF_CODE="$candidate"
            break
        fi
    done
fi

if [[ -z "$OVMF_CODE" ]]; then
    echo "ERROR: Could not locate OVMF firmware image. Set OVMF_CODE to its path." >&2
    exit 1
fi

echo "Starting QEMU VM (OVMF: $OVMF_CODE)..."
echo "-------------------"

QEMU_ARGS=(
    -s "-S" # Start the VM in a paused state (Wait for debugger to connect)
    -m "2G"
    -smp "cores=2,threads=1,sockets=1" # 2 cores
    -drive "if=pflash,format=raw,readonly=on,file=$OVMF_CODE"
    -drive "file=bazel-bin/image/disk.img,format=raw,if=ide,index=0,media=disk,snapshot=on"
    -serial "mon:stdio" # Redirect serial output to the terminal
)

CUSTOM_ARGS=()
if [[ -f .vscode/qemu_args.txt ]]; then
    read -r -a CUSTOM_ARGS < .vscode/qemu_args.txt
fi

qemu-system-x86_64 "${QEMU_ARGS[@]}" "${CUSTOM_ARGS[@]}"
QEMU_EXIT_CODE=$?

echo ""
echo "-------------------"
echo "QEMU VM stopped. ($QEMU_EXIT_CODE)"
