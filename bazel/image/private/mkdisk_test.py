"""Unit tests for the deterministic GPT + FAT32 disk image builder."""

from __future__ import annotations

import struct
import unittest
import uuid
import zlib

import mkdisk

SECTOR = 512


def _read_fat(vol: bytes, fat_sectors: int, reserved: int) -> list[int]:
    off = reserved * SECTOR
    raw = vol[off : off + fat_sectors * SECTOR]
    return list(struct.unpack(f"<{len(raw) // 4}I", raw))


def _read_chain(vol: bytes, fat: list[int], data_start: int, spc: int, start_cluster: int) -> bytes:
    out = bytearray()
    c = start_cluster
    seen = set()
    while c >= 2 and c < 0x0FFFFFF8:
        assert c not in seen, f"FAT cycle detected at cluster {c}"
        seen.add(c)
        off = (data_start + (c - 2) * spc) * SECTOR
        out.extend(vol[off : off + spc * SECTOR])
        c = fat[c] & 0x0FFFFFFF
    return bytes(out)


def _parse_dir(raw: bytes) -> dict[str, tuple[int, int, int]]:
    """Return {name: (attr, first_cluster, file_size)} supporting VFAT LFNs."""
    entries: dict[str, tuple[int, int, int]] = {}
    lfn_parts: list[tuple[int, str]] = []
    for off in range(0, len(raw), 32):
        ent = raw[off : off + 32]
        if ent[0] == 0x00:
            break
        if ent[0] == 0xE5:
            lfn_parts.clear()
            continue
        attr = ent[11]
        if attr == 0x0F:
            seq = ent[0] & 0x3F
            text_bytes = ent[1:11] + ent[14:26] + ent[28:32]
            text = text_bytes.decode("utf-16-le").split("\x00", 1)[0]
            lfn_parts.append((seq, text))
            continue

        short_base = ent[0:8].decode("ascii").rstrip(" ")
        short_ext = ent[8:11].decode("ascii").rstrip(" ")
        short_name = f"{short_base}.{short_ext}" if short_ext else short_base
        if lfn_parts:
            lfn_parts.sort(key=lambda x: x[0])
            name = "".join(part for _, part in lfn_parts)
            lfn_parts.clear()
        else:
            name = short_name

        cluster_hi = struct.unpack_from("<H", ent, 20)[0]
        cluster_lo = struct.unpack_from("<H", ent, 26)[0]
        file_size = struct.unpack_from("<I", ent, 28)[0]
        entries[name] = (attr, (cluster_hi << 16) | cluster_lo, file_size)
    return entries


class MkDiskTest(unittest.TestCase):
    def test_gpt_and_fat32_roundtrip(self) -> None:
        efi_payload = b"MZ" + bytes(range(256)) * 10  # multi-cluster
        kernel_payload = b"\x7fELF" + (b"BoltOS!" * 300)  # multi-cluster + LFN lowercase
        lfn_payload = b"long filename content"

        disk = mkdisk.build_disk_image(
            [
                ("/EFI/BOOT/BOOTX64.EFI", efi_payload),
                ("/boot/kernel", kernel_payload),
                ("/boot/a-very-long-config-filename.txt", lfn_payload),
            ],
            size_mb=40,
        )
        self.assertEqual(len(disk), 40 * 1024 * 1024)

        # Protective MBR
        mbr = disk[0:SECTOR]
        self.assertEqual(mbr[510:512], b"\x55\xaa")
        self.assertEqual(mbr[446 + 4], 0xEE)

        # Primary GPT header
        gpt = disk[SECTOR : 2 * SECTOR]
        sig, _rev, hdr_size, hdr_crc, _rsv, my_lba, alt_lba, _fu, _lu = struct.unpack_from(
            "<8sIIIIQQQQ", gpt, 0
        )
        self.assertEqual(sig, b"EFI PART")
        self.assertEqual(hdr_size, 92)
        self.assertEqual(my_lba, 1)
        self.assertEqual(alt_lba, len(disk) // SECTOR - 1)
        zeroed = gpt[:16] + b"\x00\x00\x00\x00" + gpt[20:hdr_size]
        self.assertEqual(zlib.crc32(zeroed) & 0xFFFFFFFF, hdr_crc)

        # Backup GPT header
        bak = disk[alt_lba * SECTOR : (alt_lba + 1) * SECTOR]
        bak_sig, _rev, bak_size, bak_crc, _rsv, bak_my, bak_alt = struct.unpack_from(
            "<8sIIIIQQ", bak, 0
        )
        self.assertEqual(bak_sig, b"EFI PART")
        self.assertEqual(bak_my, alt_lba)
        self.assertEqual(bak_alt, 1)
        bak_zeroed = bak[:16] + b"\x00\x00\x00\x00" + bak[20:bak_size]
        self.assertEqual(zlib.crc32(bak_zeroed) & 0xFFFFFFFF, bak_crc)

        # Primary partition entry array matches backup and CRC
        part_entry_lba, num_entries, entry_size, entry_crc = struct.unpack_from("<QIII", gpt, 72)
        entries = disk[part_entry_lba * SECTOR : part_entry_lba * SECTOR + num_entries * entry_size]
        self.assertEqual(zlib.crc32(entries) & 0xFFFFFFFF, entry_crc)
        bak_entry_lba = struct.unpack_from("<Q", bak, 72)[0]
        bak_entries = disk[bak_entry_lba * SECTOR : bak_entry_lba * SECTOR + num_entries * entry_size]
        self.assertEqual(entries, bak_entries)

        type_guid = uuid.UUID(bytes_le=entries[0:16])
        self.assertEqual(type_guid, mkdisk.ESP_TYPE_GUID)
        first_lba, last_lba = struct.unpack_from("<QQ", entries, 32)
        esp = disk[first_lba * SECTOR : (last_lba + 1) * SECTOR]

        # FAT32 BPB
        self.assertEqual(esp[510:512], b"\x55\xaa")
        self.assertEqual(esp[82:90], b"FAT32   ")
        byts_per_sec, spc, reserved, num_fats = struct.unpack_from("<HBHB", esp, 11)
        fat_sectors = struct.unpack_from("<I", esp, 36)[0]
        root_cluster = struct.unpack_from("<I", esp, 44)[0]
        self.assertEqual(byts_per_sec, 512)
        self.assertEqual(spc, 1)
        self.assertEqual(num_fats, 2)
        self.assertEqual(root_cluster, 2)

        # FAT1 == FAT2
        fat1 = esp[reserved * SECTOR : (reserved + fat_sectors) * SECTOR]
        fat2 = esp[(reserved + fat_sectors) * SECTOR : (reserved + 2 * fat_sectors) * SECTOR]
        self.assertEqual(fat1, fat2)

        fat = _read_fat(esp, fat_sectors, reserved)
        data_start = reserved + num_fats * fat_sectors

        # Walk /EFI/BOOT/BOOTX64.EFI
        root_entries = _parse_dir(_read_chain(esp, fat, data_start, spc, root_cluster))
        self.assertIn("EFI", root_entries)
        self.assertIn("boot", root_entries)

        efi_dir = _parse_dir(_read_chain(esp, fat, data_start, spc, root_entries["EFI"][1]))
        self.assertIn(".", efi_dir)
        self.assertIn("..", efi_dir)
        boot_dir = _parse_dir(_read_chain(esp, fat, data_start, spc, efi_dir["BOOT"][1]))
        _attr, clus, size = boot_dir["BOOTX64.EFI"]
        self.assertEqual(size, len(efi_payload))
        self.assertEqual(_read_chain(esp, fat, data_start, spc, clus)[:size], efi_payload)

        # Walk /boot/kernel and LFN file
        kdir = _parse_dir(_read_chain(esp, fat, data_start, spc, root_entries["boot"][1]))
        self.assertIn("kernel", kdir)
        _attr, kclus, ksize = kdir["kernel"]
        self.assertEqual(ksize, len(kernel_payload))
        self.assertEqual(_read_chain(esp, fat, data_start, spc, kclus)[:ksize], kernel_payload)

        self.assertIn("a-very-long-config-filename.txt", kdir)
        _attr, lclus, lsize = kdir["a-very-long-config-filename.txt"]
        self.assertEqual(lsize, len(lfn_payload))
        self.assertEqual(_read_chain(esp, fat, data_start, spc, lclus)[:lsize], lfn_payload)

    def test_deterministic_output(self) -> None:
        files = [("/EFI/BOOT/BOOTX64.EFI", b"abc"), ("/boot/kernel", b"xyz")]
        self.assertEqual(mkdisk.build_disk_image(files, 40), mkdisk.build_disk_image(files, 40))


if __name__ == "__main__":
    unittest.main()
