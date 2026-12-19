/**
 * @file elf.h
 * @brief ELF64 x86_64 kernel loader for the BoltOS UEFI bootloader.
 */
#pragma once

#include "boot/uefi/efi.h"
#include "runtime/types.h"

EXTERN_C_START

#define MAX_LOADED_SEGMENTS 16

#define ELF_PF_X            0x1U
#define ELF_PF_W            0x2U
#define ELF_PF_R            0x4U

typedef struct _LOADED_SEGMENT {
    UINT64 VirtualAddress;
    UINT64 PhysicalAddress;
    UINT64 MemorySize;
    UINT32 Flags;
    UINT32 Reserved;
} LOADED_SEGMENT;

typedef struct _LOADED_KERNEL {
    UINT64         EntryPoint;
    UINT64         PhysicalBase;
    UINT64         VirtualBase;
    UINT64         Size;
    UINT32         SegmentCount;
    LOADED_SEGMENT Segments[MAX_LOADED_SEGMENTS];
} LOADED_KERNEL;

EFI_STATUS
ElfLoadKernel (
    IN  EFI_BOOT_SERVICES* BootServices,
    IN  CONST UINT8*       FileData,
    IN  UINTN              FileSize,
    OUT LOADED_KERNEL*     Kernel
    );

EXTERN_C_END
