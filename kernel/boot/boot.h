#pragma once

#include "boot/protocol/protocol.h"
#include "runtime/memory/page_allocator.h"
#include "runtime/types.h"

NORETURN
SYSAPI
VOID
CommonStartupRoutine (
    IN CONST BOLT_BOOT_INFO* BootInfo,
    IN PAGE_ALLOCATOR*       PageAllocator
    );
