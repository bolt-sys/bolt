/**
 * @file paging.h
 * @brief 4-level x86_64 page table builder for the BoltOS UEFI bootloader.
 */
#pragma once

#include "boot/uefi/efi.h"
#include "boot/uefi/elf.h"
#include "runtime/types.h"

EXTERN_C_START

#define PAGE_PRESENT (1ULL << 0)
#define PAGE_RW      (1ULL << 1)
#define PAGE_PS      (1ULL << 7)
#define PAGE_NX      (1ULL << 63)

#define PAGE_SIZE_2M (2ULL * 1024ULL * 1024ULL)

typedef struct _PAGE_TABLE_BUILDER {
    EFI_BOOT_SERVICES* BootServices;
    UINT64*            Pml4;
    BOOLEAN            NxSupported;
} PAGE_TABLE_BUILDER;

EFI_STATUS
PagingInit (
    IN  EFI_BOOT_SERVICES*  BootServices,
    OUT PAGE_TABLE_BUILDER* Builder
    );

EFI_STATUS
PagingMapRange2M (
    IN PAGE_TABLE_BUILDER* Builder,
    IN UINT64              VirtStart,
    IN UINT64              PhysStart,
    IN UINT64              Size,
    IN UINT64              Flags
    );

EFI_STATUS
PagingMapRange4K (
    IN PAGE_TABLE_BUILDER* Builder,
    IN UINT64              VirtStart,
    IN UINT64              PhysStart,
    IN UINT64              Size,
    IN UINT64              Flags
    );

EFI_STATUS
PagingMapKernel (
    IN PAGE_TABLE_BUILDER*  Builder,
    IN CONST LOADED_KERNEL* Kernel
    );

EXTERN_C_END
