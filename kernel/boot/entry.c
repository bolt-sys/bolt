#include "boot/protocol/protocol.h"
#include "kernel/arch/x86_64/gdt.h"
#include "kernel/arch/x86_64/idt.h"
#include "kernel/boot/boot.h"
#include "runtime/memory/bump_allocator.h"
#include "runtime/memory/memory.h"
#include "runtime/types.h"

BUMP_ALLOCATOR g_BumpAllocator;

NORETURN
SYSAPI
VOID
StartupRoutine (
    IN CONST BOLT_BOOT_INFO* BootInfo
    )
{
    UINTN BumperIdx;

    GDTInit ();
    IDTInit ();

    if ((BootInfo == NULL) ||
        (BootInfo->Magic != BOLT_BOOT_MAGIC) ||
        (BootInfo->Version != BOLT_BOOT_VERSION) ||
        ((BootInfo->MemoryMap.EntryCount > 0) && (BootInfo->MemoryMap.Entries == NULL)))
    {
        for (;;) {
            __asm__ VOLATILE ("cli; hlt");
        }
    }

    // Because memory is uninitialized, we don't know if the memory is zeroed or not.
    RtlZeroMemory (&g_BumpAllocator, sizeof (g_BumpAllocator));

    //
    // Initialize the bump allocator
    //
    BumperIdx = 0;
    for (UINT64 i = 0; i < BootInfo->MemoryMap.EntryCount; i++) {
        CONST BOLT_MEMORY_MAP_ENTRY* Entry = &BootInfo->MemoryMap.Entries[i];

        if (Entry->Type == BOLT_MEMORY_USABLE) {
            UINT64 EndPhys;
            UINTN  RawStart;
            UINTN  RawEnd;
            UINTN  Start;
            UINTN  End;

            if (BumperIdx >= MAXIMUM_BUMPERS) {
                // Memory is too fragmented, we can't continue. This is fine but we'll lose
                // some usable memory.

                // TODO: log warning
                break;
            }

            if ((Entry->Length == 0) || (Entry->Length > (UINT64_MAX - Entry->Base))) {
                continue;
            }

            EndPhys = Entry->Base + Entry->Length;
            if (EndPhys > (UINT64_MAX - BootInfo->HhdmOffset)) {
                continue;
            }

            RawStart = (UINTN)(BootInfo->HhdmOffset + Entry->Base);
            RawEnd   = (UINTN)(BootInfo->HhdmOffset + EndPhys);

            if (RawStart > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
                continue;
            }

            Start = ALIGN_UP (RawStart, PAGE_SIZE_4K);
            End   = ALIGN_DOWN (RawEnd, PAGE_SIZE_4K);

            if (Start >= End) {
                continue;
            }

            BUMPER* bumper     = &g_BumpAllocator.bumpers[BumperIdx++];
            bumper->heap_start = Start;
            bumper->heap_end   = End;
            bumper->next       = Start;
        }
    }

    RtlBumpAllocatorInitialize (&g_BumpAllocator);

    //
    // Enter the common startup routine
    //
    // This is basically; cross-architecture, cross-platform and cross-bootloader
    // initialization.
    //
    CommonStartupRoutine (BootInfo, (PAGE_ALLOCATOR*)&g_BumpAllocator);
}
