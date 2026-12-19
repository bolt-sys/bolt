#include "kernel/boot/boot.h"

#include "kernel/main.h"
#include "kernel/memory/pool.h"
#include "kernel/memory/vmm.h"
#include "runtime/status.h"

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
    STATUS Status;

    g_BootInfo      = BootInfo;
    g_PageAllocator = PageAllocator;

    Status = PoolInit (PageAllocator);
    if (FAILED (Status)) {
        for ( ; ;) {
            __asm__ VOLATILE ("cli; hlt");
        }
    }

    Status = VmmInit (BootInfo, PageAllocator);
    if (FAILED (Status)) {
        for ( ; ;) {
            __asm__ VOLATILE ("cli; hlt");
        }
    }

    KernelMain ();
}
