#include "kernel/memory/pool.h"
#include "runtime/memory/pool_allocator.h"

STATIC POOL_ALLOCATOR g_KernelPool;

STATUS
SYSAPI
PoolInit (
    IN PAGE_ALLOCATOR* PageAllocator
    )
{
    return RtlPoolAllocatorInitialize (&g_KernelPool, PageAllocator, POOL_FLAGS_NONE);
}

STATUS
SYSAPI
AllocatePool (
    IN  UINTN  Size,
    IN  UINTN  Flags,
    OUT VOID** Address
    )
{
    return RtlAllocatePool (&g_KernelPool, Size, Flags, Address);
}

STATUS
SYSAPI
ReallocatePool (
    IN OUT VOID** Address,
    IN     UINTN  NewSize,
    IN     UINTN  Flags
    )
{
    return RtlReallocatePool (&g_KernelPool, Address, NewSize, Flags);
}

STATUS
SYSAPI
FreePool (
    IN OUT VOID** Address
    )
{
    return RtlFreePool (&g_KernelPool, Address);
}
