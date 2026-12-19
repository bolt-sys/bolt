#pragma once

#include "boot/protocol/protocol.h"
#include "kernel/arch/x86_64/paging.h"
#include "runtime/memory/page_allocator.h"
#include "runtime/types.h"

EXTERN_C_START

#define KERNEL_VMM_START 0xFFFF900000000000ULL
#define KERNEL_VMM_END   0xFFFFEFFF00000000ULL

STATUS
SYSAPI
VmmInit (
    IN CONST BOLT_BOOT_INFO* BootInfo,
    IN PAGE_ALLOCATOR*       PageAllocator
    );

STATUS
SYSAPI
AllocateVirtualMemory (
    IN  UINTN  Size,
    IN  UINTN  Flags,
    OUT VOID** Address
    );

STATUS
SYSAPI
FreeVirtualMemory (
    IN OUT VOID** Address
    );

STATUS
SYSAPI
ProtectVirtualMemory (
    IN VOID* Address,
    IN UINTN Size,
    IN UINTN Flags
    );

STATUS
SYSAPI
MapPhysicalMemory (
    IN  UINTN  PhysicalAddress,
    IN  UINTN  Size,
    IN  UINTN  Flags,
    OUT VOID** VirtualAddress
    );

STATUS
SYSAPI
UnmapPhysicalMemory (
    IN OUT VOID** VirtualAddress
    );

STATUS
SYSAPI
TranslateVirtualAddress (
    IN  CONST VOID* VirtualAddress,
    OUT UINTN*      PhysicalAddress
    );

PAGING_CONTEXT*
SYSAPI
VmmGetKernelPaging (
    VOID
    );

EXTERN_C_END
