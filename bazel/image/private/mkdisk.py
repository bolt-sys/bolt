#!/usr/bin/env python3
"""Deterministic pure-Python GPT + FAT32 EFI System Partition disk image builder."""

from __future__ import annotations

import argparse
import os
import re
import struct
import sys
import uuid
import zlib
from dataclasses import dataclass, field

SECTOR_SIZE = 512
GPT_HEADER_SIZE = 92
GPT_ENTRY_SIZE = 128
GPT_ENTRY_COUNT = 128
GPT_ENTRY_SECTORS = (GPT_ENTRY_COUNT * GPT_ENTRY_SIZE) // SECTOR_SIZE  # 32

ESP_TYPE_GUID = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")
DISK_GUID = uuid.UUID("B0170500-0000-4000-8000-000000000001")
ESP_PART_GUID = uuid.UUID("B0170500-0000-4000-8000-000000000002")

VOLUME_ID = 0xB0170501
VOLUME_LABEL = b"BOLTOS     "  # 11 bytes

# Fixed DOS timestamp: 2026-01-01 00:00:00
DOS_TIME = 0x0000
DOS_DATE = ((2026 - 1980) << 9) | (1 << 5) | 1

FAT32_EOC = 0x0FFFFFFF
FAT32_RESERVED_SECTORS = 32
FAT32_NUM_FATS = 2
FAT32_FSINFO_SECTOR = 1
FAT32_BACKUP_BOOT_SECTOR = 6
FAT32_ROOT_CLUSTER = 2

DIR_ATTR_READ_ONLY = 0x01
DIR_ATTR_HIDDEN = 0x02
DIR_ATTR_SYSTEM = 0x04
DIR_ATTR_VOLUME_ID = 0x08
DIR_ATTR_DIRECTORY = 0x10
DIR_ATTR_ARCHIVE = 0x20
DIR_ATTR_LFN = 0x0F

_VALID_SHORT_RE = re.compile(r"^[A-Z0-9!#$%&'()\-\@^_`{}~]+$")


def _guid_le(guid: uuid.UUID) -> bytes:
    return guid.bytes_le


def _lfn_checksum(short_name_11: bytes) -> int:
    assert len(short_name_11) == 11
    chk = 0
    for b in short_name_11:
        chk = (((chk & 1) << 7) | (chk >> 1)) + b
        chk &= 0xFF
    return chk


def _is_strict_83_upper(name: str) -> bool:
    if name.startswith(".") or name.endswith("."):
        return False
    parts = name.split(".")
    if len(parts) > 2:
        return False
    base = parts[0]
    ext = parts[1] if len(parts) == 2 else ""
    if not (1 <= len(base) <= 8) or len(ext) > 3:
        return False
    if not _VALID_SHORT_RE.match(base):
        return False
    if ext and not _VALID_SHORT_RE.match(ext):
        return False
    return True


def _sanitize_short_part(text: str) -> str:
    out = []
    for ch in text.upper():
        if _VALID_SHORT_RE.match(ch):
            out.append(ch)
        elif ch not in (" ", "."):
            out.append("_")
    return "".join(out)


def _format_short_11(name: str) -> bytes:
    parts = name.split(".")
    base = parts[0]
    ext = parts[1] if len(parts) == 2 else ""
    return base.ljust(8, " ").encode("ascii") + ext.ljust(3, " ").encode("ascii")


def _make_short_name(name: str, used: set[bytes]) -> tuple[bytes, bool]:
    """Return (short_name_11_bytes, needs_lfn)."""
    if _is_strict_83_upper(name):
        s11 = _format_short_11(name)
        if s11 not in used:
            used.add(s11)
            return s11, False

    if "." in name and not name.startswith("."):
        base_raw, ext_raw = name.rsplit(".", 1)
    else:
        base_raw, ext_raw = name, ""

    base = _sanitize_short_part(base_raw)
    ext = _sanitize_short_part(ext_raw)[:3]
    if not base:
        base = "FILE"

    # Try direct uppercase form first (still emitting LFN to preserve case/name).
    if len(base) <= 8 and len(ext_raw) <= 3:
        cand = base.ljust(8, " ").encode("ascii") + ext.ljust(3, " ").encode("ascii")
        if cand not in used:
            used.add(cand)
            return cand, True

    for n in range(1, 100000):
        suffix = f"~{n}"
        prefix = base[: 8 - len(suffix)]
        cand = (prefix + suffix).ljust(8, " ").encode("ascii") + ext.ljust(3, " ").encode("ascii")
        if cand not in used:
            used.add(cand)
            return cand, True

    raise RuntimeError(f"Could not generate unique short name for {name!r}")


def _encode_lfn_entries(name: str, short_11: bytes) -> list[bytes]:
    checksum = _lfn_checksum(short_11)
    utf16 = name.encode("utf-16-le") + b"\x00\x00"
    # Pad to multiple of 13 UTF-16 code units (26 bytes) with 0xFFFF.
    rem = len(utf16) % 26
    if rem != 0:
        utf16 += b"\xff" * (26 - rem)

    chunks = [utf16[i : i + 26] for i in range(0, len(utf16), 26)]
    entries: list[bytes] = []
    count = len(chunks)
    for idx in range(count, 0, -1):
        chunk = chunks[idx - 1]
        seq = idx | (0x40 if idx == count else 0)
        entry = struct.pack(
            "<B10sBBB12sH4s",
            seq,
            chunk[0:10],
            DIR_ATTR_LFN,
            0,
            checksum,
            chunk[10:22],
            0,
            chunk[22:26],
        )
        entries.append(entry)
    return entries


def _pack_short_entry(short_11: bytes, attr: int, first_cluster: int, file_size: int) -> bytes:
    cluster_hi = (first_cluster >> 16) & 0xFFFF
    cluster_lo = first_cluster & 0xFFFF
    return struct.pack(
        "<11sBBBHHHHHHHI",
        short_11,
        attr,
        0,  # NTRes
        0,  # CrtTimeTenth
        DOS_TIME,
        DOS_DATE,
        DOS_DATE,
        cluster_hi,
        DOS_TIME,
        DOS_DATE,
        cluster_lo,
        file_size,
    )


@dataclass
class _DirNode:
    name: str
    dirs: dict[str, _DirNode] = field(default_factory=dict)
    files: dict[str, bytes] = field(default_factory=dict)
    cluster: int = 0


def _compute_fat_geometry(part_sectors: int, sectors_per_cluster: int = 1) -> tuple[int, int]:
    fat_sectors = 1
    while True:
        data_sectors = part_sectors - FAT32_RESERVED_SECTORS - (FAT32_NUM_FATS * fat_sectors)
        cluster_count = data_sectors // sectors_per_cluster
        needed = ((cluster_count + 2) * 4 + SECTOR_SIZE - 1) // SECTOR_SIZE
        if needed == fat_sectors:
            if cluster_count < 65525:
                raise ValueError(
                    f"FAT32 requires >= 65525 clusters, got {cluster_count} "
                    f"(increase disk size_mb)"
                )
            return fat_sectors, cluster_count
        fat_sectors = needed


def _build_fat32_volume(part_sectors: int, files: list[tuple[str, bytes]]) -> bytearray:
    spc = 1
    fat_sectors, cluster_count = _compute_fat_geometry(part_sectors, spc)
    cluster_size = spc * SECTOR_SIZE
    data_start_sector = FAT32_RESERVED_SECTORS + FAT32_NUM_FATS * fat_sectors

    vol = bytearray(part_sectors * SECTOR_SIZE)
    fat = [0] * (cluster_count + 2)
    fat[0] = 0x0FFFFFF8
    fat[1] = FAT32_EOC
    next_free_cluster = FAT32_ROOT_CLUSTER

    def alloc_chain(byte_len: int) -> list[int]:
        nonlocal next_free_cluster
        num_clusters = max(1, (byte_len + cluster_size - 1) // cluster_size)
        if next_free_cluster + num_clusters > cluster_count + 2:
            raise RuntimeError("Disk image out of space")
        chain = list(range(next_free_cluster, next_free_cluster + num_clusters))
        next_free_cluster += num_clusters
        for i, c in enumerate(chain):
            fat[c] = chain[i + 1] if i + 1 < len(chain) else FAT32_EOC
        return chain

    def write_chain(chain: list[int], data: bytes) -> None:
        for i, c in enumerate(chain):
            sec = data_start_sector + (c - 2) * spc
            off = sec * SECTOR_SIZE
            chunk = data[i * cluster_size : (i + 1) * cluster_size]
            vol[off : off + len(chunk)] = chunk

    root = _DirNode(name="")
    for dest_path, content in sorted(files, key=lambda x: x[0]):
        norm = dest_path.replace("\\", "/").strip("/")
        if not norm:
            raise ValueError(f"Invalid empty destination path: {dest_path!r}")
        parts = [p for p in norm.split("/") if p]
        node = root
        for part in parts[:-1]:
            if part in node.files:
                raise ValueError(f"Path conflict: {part!r} is both a file and directory")
            if part not in node.dirs:
                node.dirs[part] = _DirNode(name=part)
            node = node.dirs[part]
        fname = parts[-1]
        if fname in node.dirs:
            raise ValueError(f"Path conflict: {fname!r} is both a directory and file")
        node.files[fname] = content

    # Assign root cluster first (must be cluster 2).
    root.cluster = alloc_chain(1)[0]
    assert root.cluster == FAT32_ROOT_CLUSTER

    def serialize_dir(node: _DirNode, parent_cluster: int) -> None:
        raw = bytearray()
        used_short: set[bytes] = set()

        if node is not root:
            raw.extend(_pack_short_entry(b".          ", DIR_ATTR_DIRECTORY, node.cluster, 0))
            dotdot_cluster = 0 if parent_cluster == FAT32_ROOT_CLUSTER else parent_cluster
            raw.extend(_pack_short_entry(b"..         ", DIR_ATTR_DIRECTORY, dotdot_cluster, 0))

        # Directories sorted deterministically.
        for dname in sorted(node.dirs.keys()):
            child = node.dirs[dname]
            short_11, needs_lfn = _make_short_name(dname, used_short)
            child.cluster = alloc_chain(1)[0]
            if needs_lfn:
                for lfn in _encode_lfn_entries(dname, short_11):
                    raw.extend(lfn)
            raw.extend(_pack_short_entry(short_11, DIR_ATTR_DIRECTORY, child.cluster, 0))

        # Files sorted deterministically.
        for fname in sorted(node.files.keys()):
            data = node.files[fname]
            short_11, needs_lfn = _make_short_name(fname, used_short)
            if len(data) > 0:
                chain = alloc_chain(len(data))
                write_chain(chain, data)
                first_cluster = chain[0]
            else:
                first_cluster = 0
            if needs_lfn:
                for lfn in _encode_lfn_entries(fname, short_11):
                    raw.extend(lfn)
            raw.extend(_pack_short_entry(short_11, DIR_ATTR_ARCHIVE, first_cluster, len(data)))

        # If directory needs more than 1 cluster, allocate a fresh chain starting at node.cluster.
        needed_clusters = max(1, (len(raw) + cluster_size - 1) // cluster_size)
        dir_chain = [node.cluster]
        if needed_clusters > 1:
            extra = alloc_chain((needed_clusters - 1) * cluster_size)
            fat[node.cluster] = extra[0]
            dir_chain.extend(extra)
        write_chain(dir_chain, bytes(raw))

        for dname in sorted(node.dirs.keys()):
            serialize_dir(node.dirs[dname], node.cluster)

    serialize_dir(root, FAT32_ROOT_CLUSTER)

    # Build BPB boot sector (512 bytes).
    boot = bytearray(SECTOR_SIZE)
    boot[0:3] = b"\xeb\x58\x90"
    boot[3:11] = b"BOLTOS  "
    struct.pack_into(
        "<HBHBHHBHHHII",
        boot,
        11,
        SECTOR_SIZE,  # BytsPerSec
        spc,  # SecPerClus
        FAT32_RESERVED_SECTORS,  # RsvdSecCnt
        FAT32_NUM_FATS,  # NumFATs
        0,  # RootEntCnt
        0,  # TotSec16
        0xF8,  # Media
        0,  # FATSz16
        63,  # SecPerTrk
        255,  # NumHeads
        2048,  # HiddSec
        part_sectors,  # TotSec32
    )
    struct.pack_into(
        "<IHHIHH12sBBBI11s8s",
        boot,
        36,
        fat_sectors,  # FATSz32
        0,  # ExtFlags
        0,  # FSVer
        FAT32_ROOT_CLUSTER,  # RootClus
        FAT32_FSINFO_SECTOR,  # FSInfo
        FAT32_BACKUP_BOOT_SECTOR,  # BkBootSec
        b"\x00" * 12,  # Reserved
        0x80,  # DrvNum
        0,  # Reserved1
        0x29,  # BootSig
        VOLUME_ID,  # VolID
        VOLUME_LABEL,  # VolLab
        b"FAT32   ",  # FilSysType
    )
    boot[510:512] = b"\x55\xaa"

    # Build FSInfo sector (512 bytes).
    free_count = (cluster_count + 2) - next_free_cluster
    fsinfo = bytearray(SECTOR_SIZE)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<I", fsinfo, 484, 0x61417272)
    struct.pack_into("<II", fsinfo, 488, free_count, next_free_cluster)
    struct.pack_into("<I", fsinfo, 508, 0xAA550000)

    # Write primary and backup boot + FSInfo sectors.
    vol[0:SECTOR_SIZE] = boot
    vol[FAT32_FSINFO_SECTOR * SECTOR_SIZE : (FAT32_FSINFO_SECTOR + 1) * SECTOR_SIZE] = fsinfo
    backup_off = FAT32_BACKUP_BOOT_SECTOR * SECTOR_SIZE
    vol[backup_off : backup_off + SECTOR_SIZE] = boot
    vol[backup_off + SECTOR_SIZE : backup_off + 2 * SECTOR_SIZE] = fsinfo

    # Serialize FAT1 and mirror into FAT2.
    fat_bytes = struct.pack(f"<{len(fat)}I", *fat)
    fat_padded = fat_bytes.ljust(fat_sectors * SECTOR_SIZE, b"\x00")
    for fat_idx in range(FAT32_NUM_FATS):
        off = (FAT32_RESERVED_SECTORS + fat_idx * fat_sectors) * SECTOR_SIZE
        vol[off : off + len(fat_padded)] = fat_padded

    return vol


def _build_gpt_header(
    my_lba: int,
    alt_lba: int,
    first_usable_lba: int,
    last_usable_lba: int,
    part_entry_lba: int,
    part_entry_crc32: int,
) -> bytes:
    header = struct.pack(
        "<8sIIIIQQQQ16sQIII",
        b"EFI PART",
        0x00010000,  # Revision 1.0
        GPT_HEADER_SIZE,
        0,  # HeaderCRC32 placeholder
        0,  # Reserved
        my_lba,
        alt_lba,
        first_usable_lba,
        last_usable_lba,
        _guid_le(DISK_GUID),
        part_entry_lba,
        GPT_ENTRY_COUNT,
        GPT_ENTRY_SIZE,
        part_entry_crc32,
    )
    crc = zlib.crc32(header) & 0xFFFFFFFF
    header = header[:16] + struct.pack("<I", crc) + header[20:]
    return header.ljust(SECTOR_SIZE, b"\x00")


def build_disk_image(files: list[tuple[str, bytes]], size_mb: int = 64) -> bytes:
    """Build a deterministic GPT-partitioned raw disk image containing a FAT32 ESP."""
    if size_mb < 36:
        raise ValueError(f"size_mb must be >= 36 for FAT32, got {size_mb}")

    total_sectors = (size_mb * 1024 * 1024) // SECTOR_SIZE
    first_usable_lba = 2 + GPT_ENTRY_SECTORS  # 34
    last_usable_lba = total_sectors - 1 - GPT_ENTRY_SECTORS - 1  # total - 34

    part_first_lba = 2048
    part_last_lba = total_sectors - 2048 - 1
    part_sectors = part_last_lba - part_first_lba + 1

    disk = bytearray(total_sectors * SECTOR_SIZE)

    # Protective MBR (LBA 0).
    mbr = bytearray(SECTOR_SIZE)
    mbr_part = struct.pack(
        "<B3sB3sII",
        0x00,  # Non-bootable
        b"\x00\x02\x00",  # Starting CHS
        0xEE,  # GPT protective partition type
        b"\xff\xff\xff",  # Ending CHS
        1,  # First LBA
        min(0xFFFFFFFF, total_sectors - 1),  # Size in sectors
    )
    mbr[446 : 446 + 16] = mbr_part
    mbr[510:512] = b"\x55\xaa"
    disk[0:SECTOR_SIZE] = mbr

    # Partition entry array (128 entries * 128 bytes).
    entries = bytearray(GPT_ENTRY_COUNT * GPT_ENTRY_SIZE)
    part_name = "EFI System Partition".encode("utf-16-le").ljust(72, b"\x00")
    entries[0:GPT_ENTRY_SIZE] = struct.pack(
        "<16s16sQQQ72s",
        _guid_le(ESP_TYPE_GUID),
        _guid_le(ESP_PART_GUID),
        part_first_lba,
        part_last_lba,
        0,  # Attributes
        part_name,
    )
    entries_crc = zlib.crc32(entries) & 0xFFFFFFFF

    backup_header_lba = total_sectors - 1
    backup_entries_lba = total_sectors - 1 - GPT_ENTRY_SECTORS

    # Primary GPT header + entries.
    primary_header = _build_gpt_header(
        my_lba=1,
        alt_lba=backup_header_lba,
        first_usable_lba=first_usable_lba,
        last_usable_lba=last_usable_lba,
        part_entry_lba=2,
        part_entry_crc32=entries_crc,
    )
    disk[SECTOR_SIZE : 2 * SECTOR_SIZE] = primary_header
    disk[2 * SECTOR_SIZE : (2 + GPT_ENTRY_SECTORS) * SECTOR_SIZE] = entries

    # Backup entries + backup GPT header.
    backup_header = _build_gpt_header(
        my_lba=backup_header_lba,
        alt_lba=1,
        first_usable_lba=first_usable_lba,
        last_usable_lba=last_usable_lba,
        part_entry_lba=backup_entries_lba,
        part_entry_crc32=entries_crc,
    )
    disk[backup_entries_lba * SECTOR_SIZE : backup_header_lba * SECTOR_SIZE] = entries
    disk[backup_header_lba * SECTOR_SIZE : total_sectors * SECTOR_SIZE] = backup_header

    # FAT32 EFI System Partition.
    fat32 = _build_fat32_volume(part_sectors, files)
    esp_off = part_first_lba * SECTOR_SIZE
    disk[esp_off : esp_off + len(fat32)] = fat32

    return bytes(disk)


def _parse_file_arg(spec: str) -> tuple[str, str]:
    # Split on the last ':' so Windows-like paths stay safe if ever needed.
    if ":" not in spec:
        raise argparse.ArgumentTypeError(f"Expected LOCAL:DEST, got {spec!r}")
    local_path, dest_path = spec.rsplit(":", 1)
    if not local_path or not dest_path:
        raise argparse.ArgumentTypeError(f"Expected non-empty LOCAL:DEST, got {spec!r}")
    return local_path, dest_path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build a GPT + FAT32 EFI disk image.")
    parser.add_argument("--output", required=True, help="Output raw disk image path.")
    parser.add_argument("--size-mb", type=int, default=64, help="Total disk size in MiB.")
    parser.add_argument(
        "--file",
        dest="files",
        action="append",
        default=[],
        type=_parse_file_arg,
        help="Mapping LOCAL_PATH:FAT32_DEST_PATH (repeatable).",
    )
    args = parser.parse_args(argv)

    loaded_files: list[tuple[str, bytes]] = []
    for local_path, dest_path in args.files:
        with open(local_path, "rb") as f:
            loaded_files.append((dest_path, f.read()))

    image = build_disk_image(loaded_files, size_mb=args.size_mb)
    out_dir = os.path.dirname(args.output)
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    with open(args.output, "wb") as f:
        f.write(image)
    return 0


if __name__ == "__main__":
    sys.exit(main())
