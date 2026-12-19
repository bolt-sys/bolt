#include "kernel/boot/boot.h"

#include "kernel/main.h"

CONST BOLT_BOOT_INFO* g_BootInfo;
PAGE_ALLOCATOR*       g_PageAllocator;

NORETURN
SYSAPI
VOID
CommonStartupRoutine (
    IN CONST BOLT_BOOT_INFO* BootInfo,
    IN PAGE_ALLOCATOR*       PageAllocator
    )
{
    g_BootInfo      = BootInfo;
    g_PageAllocator = PageAllocator;

    KernelMain ();
}

// TODO: General purpose memory allocation functions using slab allocator
