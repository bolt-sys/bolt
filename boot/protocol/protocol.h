/**
 * @file protocol.h
 * @brief BoltOS Boot Protocol specification and ABI structures.
 *
 * Entry contract (x86_64):
 *  - 64-bit long mode with 4-level paging enabled.
 *  - Higher-Half Direct Map (HHDM) maps physical memory starting at BOLT_HHDM_OFFSET.
 *  - Kernel PT_LOAD segments are mapped at their linked virtual addresses with W^X permissions.
 *  - Interrupts are disabled (CLI) and the direction flag is clear (CLD).
 *  - Legacy 8259 PICs are masked.
 *  - Calling convention is System V AMD64 ABI (SYSAPI).
 *  - RSP points to a 16-byte aligned kernel stack in HHDM with a dummy 0 return address
 *    pushed so that RSP % 16 == 8 upon entry to the kernel entry point.
 *  - RDI contains a pointer to CONST BOLT_BOOT_INFO (HHDM virtual address).
 */
#pragma once

#include "runtime/types.h"

EXTERN_C_START

#define BOLT_BOOT_MAGIC                 0x544C4F42544F4F42ULL// "BOOTBOLT" (little-endian)
#define BOLT_BOOT_VERSION               1U

#define BOLT_HHDM_OFFSET                0xFFFF800000000000ULL

#define BOLT_BOOT_FLAG_FRAMEBUFFER      BIT(0)
#define BOLT_BOOT_FLAG_ACPI_RSDP        BIT(1)
#define BOLT_BOOT_FLAG_EFI_SYSTEM_TABLE BIT(2)

typedef enum _BOLT_MEMORY_TYPE {
    BOLT_MEMORY_RESERVED               = 0,
    BOLT_MEMORY_USABLE                 = 1,
    BOLT_MEMORY_BOOTLOADER_RECLAIMABLE = 2,
    BOLT_MEMORY_ACPI_RECLAIMABLE       = 3,
    BOLT_MEMORY_ACPI_NVS               = 4,
    BOLT_MEMORY_BAD_MEMORY             = 5,
    BOLT_MEMORY_KERNEL_AND_MODULES     = 6,
    BOLT_MEMORY_FRAMEBUFFER            = 7,
    BOLT_MEMORY_EFI_RUNTIME_SERVICES   = 8,
} BOLT_MEMORY_TYPE;

typedef struct _BOLT_MEMORY_MAP_ENTRY {
    UINT64 Base;
    UINT64 Length;
    UINT32 Type;
    UINT32 Reserved;
} BOLT_MEMORY_MAP_ENTRY;

STATIC_ASSERT (sizeof (BOLT_MEMORY_MAP_ENTRY) == 24, "BOLT_MEMORY_MAP_ENTRY size mismatch");

typedef struct _BOLT_MEMORY_MAP {
    BOLT_MEMORY_MAP_ENTRY* Entries;
    UINT64                 EntryCount;
} BOLT_MEMORY_MAP;

typedef struct _BOLT_FRAMEBUFFER {
    UINT64 PhysicalBase;
    UINT64 Size;
    UINT32 Width;
    UINT32 Height;
    UINT32 PixelsPerScanLine;
    UINT32 BitsPerPixel;
    UINT32 RedMask;
    UINT32 GreenMask;
    UINT32 BlueMask;
    UINT32 ReservedMask;
} BOLT_FRAMEBUFFER;

typedef struct _BOLT_BOOT_INFO {
    UINT64           Magic;
    UINT32           Version;
    UINT32           Flags;
    UINT64           HhdmOffset;
    UINT64           KernelPhysicalBase;
    UINT64           KernelVirtualBase;
    UINT64           KernelSize;
    BOLT_MEMORY_MAP  MemoryMap;
    BOLT_FRAMEBUFFER Framebuffer;
    UINT64           AcpiRsdpPhysical;
    UINT64           EfiSystemTablePhysical;
} BOLT_BOOT_INFO;

STATIC_ASSERT (__builtin_offsetof (BOLT_BOOT_INFO, Magic) == 0, "BOLT_BOOT_INFO.Magic offset mismatch");
STATIC_ASSERT (__builtin_offsetof (BOLT_BOOT_INFO, Version) == 8, "BOLT_BOOT_INFO.Version offset mismatch");
STATIC_ASSERT (__builtin_offsetof (BOLT_BOOT_INFO, Flags) == 12, "BOLT_BOOT_INFO.Flags offset mismatch");
STATIC_ASSERT (__builtin_offsetof (BOLT_BOOT_INFO, HhdmOffset) == 16, "BOLT_BOOT_INFO.HhdmOffset offset mismatch");
STATIC_ASSERT (__builtin_offsetof (BOLT_BOOT_INFO, MemoryMap) == 48, "BOLT_BOOT_INFO.MemoryMap offset mismatch");

#if defined (__x86_64__)
typedef VOID (__attribute__ ((sysv_abi))* BOLT_KERNEL_ENTRY)(
    IN CONST BOLT_BOOT_INFO* BootInfo
    );
#else
typedef VOID (* BOLT_KERNEL_ENTRY)(
    IN CONST BOLT_BOOT_INFO* BootInfo
    );
#endif

EXTERN_C_END
