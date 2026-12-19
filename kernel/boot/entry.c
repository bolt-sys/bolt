#include "boot/protocol/protocol.h"
#include "kernel/arch/x86_64/gdt.h"
#include "kernel/arch/x86_64/idt.h"
#include "kernel/boot/boot.h"
#include "runtime/memory/buddy_allocator.h"
#include "runtime/memory/memory.h"
#include "runtime/types.h"

BUDDY_ALLOCATOR g_BuddyAllocator;

NORETURN
SYSAPI
VOID
StartupRoutine (
    IN CONST BOLT_BOOT_INFO* BootInfo
    )
{
    GDTInit ();
    IDTInit ();

    if ((BootInfo == NULL) ||
        (BootInfo->Magic != BOLT_BOOT_MAGIC) ||
        (BootInfo->Version != BOLT_BOOT_VERSION) ||
        ((BootInfo->MemoryMap.EntryCount > 0) && (BootInfo->MemoryMap.Entries == NULL)))
    {
        for ( ; ;) {
            __asm__ VOLATILE ("cli; hlt");
        }
    }

    //
    // Initialize the buddy allocator
    //
    RtlBuddyAllocatorInitialize (&g_BuddyAllocator);

    for (UINT64 i = 0; i < BootInfo->MemoryMap.EntryCount; i++) {
        CONST BOLT_MEMORY_MAP_ENTRY* Entry = &BootInfo->MemoryMap.Entries[i];

        if (Entry->Type == BOLT_MEMORY_USABLE) {
            UINT64 EndPhys;
            STATUS Status;

            if ((Entry->Length == 0) || (Entry->Length > (UINT64_MAX - Entry->Base))) {
                continue;
            }

            EndPhys = Entry->Base + Entry->Length;
            if (EndPhys > (UINT64_MAX - BootInfo->HhdmOffset)) {
                continue;
            }

            Status = RtlBuddyAllocatorAddRegion (
                       &g_BuddyAllocator,
                       (UINTN)(BootInfo->HhdmOffset + Entry->Base),
                       (UINTN)Entry->Length
                       );
            if (Status == STATUS_OUT_OF_RESOURCES) {
                // Memory is too fragmented, we can't continue. This is fine but we'll lose
                // some usable memory.

                // TODO: log warning
                break;
            }
        }
    }

    //
    // Enter the common startup routine
    //
    // This is basically; cross-architecture, cross-platform and cross-bootloader
    // initialization.
    //
    CommonStartupRoutine (BootInfo, (PAGE_ALLOCATOR*)&g_BuddyAllocator);
}
