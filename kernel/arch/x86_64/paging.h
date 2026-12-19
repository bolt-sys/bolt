/**
 * @file paging.h
 * @brief x86_64 4-level paging driver.
 */
#pragma once

#include "runtime/memory/page_allocator.h"
#include "runtime/types.h"

EXTERN_C_START

#define X86_PTE_PRESENT   BIT(0)
#define X86_PTE_RW        BIT(1)
#define X86_PTE_USER      BIT(2)
#define X86_PTE_PWT       BIT(3)
#define X86_PTE_PCD       BIT(4)
#define X86_PTE_ACCESSED  BIT(5)
#define X86_PTE_DIRTY     BIT(6)
#define X86_PTE_PS        BIT(7)
#define X86_PTE_GLOBAL    BIT(8)
#define X86_PTE_NX        BIT(63)
#define X86_PTE_ADDR_MASK 0x000FFFFFFFFFF000ULL

typedef struct _PAGING_CONTEXT {
    UINT64          Pml4Physical;
    UINT64*         Pml4Virtual;
    UINT64          HhdmOffset;
    PAGE_ALLOCATOR* PageAllocator;
    BOOLEAN         NxSupported;
} PAGING_CONTEXT;

STATUS
SYSAPI
PagingInitCurrent (
    OUT PAGING_CONTEXT* Context,
    IN  UINT64          HhdmOffset,
    IN  PAGE_ALLOCATOR* PageAllocator
    );

STATUS
SYSAPI
PagingClearLowerHalf (
    IN OUT PAGING_CONTEXT* Context
    );

STATUS
SYSAPI
PagingCreateAddressSpace (
    OUT PAGING_CONTEXT*       NewContext,
    IN  CONST PAGING_CONTEXT* KernelContext
    );

STATUS
SYSAPI
PagingDestroyAddressSpace (
    IN OUT PAGING_CONTEXT* Context
    );

VOID
SYSAPI
PagingActivate (
    IN CONST PAGING_CONTEXT* Context
    );

VOID
SYSAPI
PagingFlushPage (
    IN UINTN VirtualAddress
    );

VOID
SYSAPI
PagingFlushAll (
    VOID
    );

STATUS
SYSAPI
PagingMapPage (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           PhysicalAddress,
    IN     UINTN           Flags
    );

STATUS
SYSAPI
PagingMapRange (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           PhysicalAddress,
    IN     UINTN           Size,
    IN     UINTN           Flags
    );

STATUS
SYSAPI
PagingUnmapPage (
    IN OUT       PAGING_CONTEXT* Context,
    IN           UINTN           VirtualAddress,
    OUT OPTIONAL UINTN*          OutPhysicalAddress
    );

STATUS
SYSAPI
PagingUnmapRange (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           Size
    );

STATUS
SYSAPI
PagingProtectPage (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           Flags
    );

STATUS
SYSAPI
PagingProtectRange (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           Size,
    IN     UINTN           Flags
    );

STATUS
SYSAPI
PagingTranslate (
    IN  CONST PAGING_CONTEXT* Context,
    IN  UINTN                 VirtualAddress,
    OUT UINTN*                PhysicalAddress,
    OUT OPTIONAL UINTN*       Flags
    );

EXTERN_C_END
