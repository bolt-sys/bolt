#pragma once

#include "runtime/memory/page_allocator.h"
#include "runtime/memory/pool_allocator.h"
#include "runtime/status.h"
#include "runtime/types.h"

EXTERN_C_START

STATUS
SYSAPI
PoolInit (
    IN PAGE_ALLOCATOR* PageAllocator
    );

STATUS
SYSAPI
AllocatePool (
    IN  UINTN  Size,
    IN  UINTN  Flags,
    OUT VOID** Address
    );

STATUS
SYSAPI
ReallocatePool (
    IN OUT VOID** Address,
    IN     UINTN  NewSize,
    IN     UINTN  Flags
    );

STATUS
SYSAPI
FreePool (
    IN OUT VOID** Address
    );

EXTERN_C_END
