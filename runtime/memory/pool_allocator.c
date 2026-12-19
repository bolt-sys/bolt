#include "runtime/memory/pool_allocator.h"

#include "runtime/memory/memory.h"

// ------------------------------------------------------------------ Helpers

STATIC
UINT32
PoolSelectCacheIndex (
    IN UINTN TotalSize
    )
{
    for (UINT32 i = 0; i < POOL_CACHE_COUNT; i++) {
        if (((UINTN)POOL_MIN_SLAB_SIZE << i) >= TotalSize) {
            return i;
        }
    }

    return POOL_LARGE_ALLOC;
}

STATIC
STATUS
PoolValidateHeader (
    IN  CONST VOID*   Ptr,
    OUT POOL_HEADER** HeaderOut
    )
{
    UINTN        Addr;
    POOL_HEADER* Header;

    Addr = (UINTN)Ptr;

    if ((Addr < sizeof (POOL_HEADER)) || !IS_ALIGNED (Addr, sizeof (POOL_HEADER))) {
        return STATUS_INVALID_ALIGNMENT;
    }

    Header = ((POOL_HEADER*)Ptr) - 1;

    if (Header->Magic != POOL_HEADER_MAGIC) {
        return STATUS_INVALID_ADDRESS;
    }

    if ((Header->CacheIndex >= POOL_CACHE_COUNT) && (Header->CacheIndex != POOL_LARGE_ALLOC)) {
        return STATUS_INVALID_ADDRESS;
    }

    *HeaderOut = Header;
    return STATUS_SUCCESS;
}

// ---------------------------------------------------------------- Public API

STATUS
SYSAPI
RtlPoolAllocatorInitialize (
    OUT POOL_ALLOCATOR* Pool,
    IN  PAGE_ALLOCATOR* BaseAllocator,
    IN  UINTN           Flags
    )
{
    STATUS Status;

    Status = STATUS_SUCCESS;

    if ((Pool == NULL) || (BaseAllocator == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    RtlZeroMemory (Pool, sizeof (*Pool));

    for (UINTN i = 0; i < POOL_CACHE_COUNT; i++) {
        UINTN ObjectSize = (UINTN)POOL_MIN_SLAB_SIZE << i;

        Status = RtlCreateSlabCache (
                   &Pool->Caches[i],
                   BaseAllocator,
                   ObjectSize,
                   SLAB_CACHE_FLAGS_NONE,
                   NULL,
                   NULL
                   );
        if (FAILED (Status)) {
            for (UINTN j = 0; j < i; j++) {
                if (Pool->Caches[j] != NULL) {
                    RtlDestroySlabCache (&Pool->Caches[j]);
                }
            }

            RtlZeroMemory (Pool, sizeof (*Pool));
            goto Exit;
        }
    }

    Pool->BaseAllocator = BaseAllocator;
    Pool->Flags         = Flags;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlPoolAllocatorDestroy (
    IN OUT POOL_ALLOCATOR* Pool
    )
{
    STATUS Status;
    STATUS FirstError;

    Status     = STATUS_SUCCESS;
    FirstError = STATUS_SUCCESS;

    if (Pool == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Pool->BaseAllocator == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    for (UINTN i = 0; i < POOL_CACHE_COUNT; i++) {
        if (Pool->Caches[i] != NULL) {
            Status = RtlDestroySlabCache (&Pool->Caches[i]);
            if (FAILED (Status) && SUCCEEDED (FirstError)) {
                FirstError = Status;
            }
        }
    }

    if (SUCCEEDED (FirstError)) {
        RtlZeroMemory (Pool, sizeof (*Pool));
    }

    Status = FirstError;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlAllocatePool (
    IN OUT POOL_ALLOCATOR* Pool,
    IN     UINTN           Size,
    IN     UINTN           Flags,
    OUT    VOID**          Address
    )
{
    STATUS       Status;
    UINTN        TotalSize;
    UINT32       CacheIndex;
    VOID*        Raw;
    POOL_HEADER* Header;
    VOID*        UserPtr;

    Status = STATUS_SUCCESS;
    Raw    = NULL;

    if ((Pool == NULL) || (Address == NULL) || (Size == 0)) {
        if (Address != NULL) {
            *Address = NULL;
        }

        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    *Address = NULL;

    if (Pool->BaseAllocator == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    if (Size > (UINTN_MAX - sizeof (POOL_HEADER))) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    TotalSize  = Size + sizeof (POOL_HEADER);
    CacheIndex = PoolSelectCacheIndex (TotalSize);

    if (CacheIndex < POOL_CACHE_COUNT) {
        Status = RtlSlabAllocate (Pool->Caches[CacheIndex], SLAB_CACHE_FLAGS_NONE, &Raw);
    } else {
        UINTN Pages;

        if (TotalSize > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
            Status = STATUS_OUT_OF_MEMORY;
            goto Exit;
        }

        Pages  = ALIGN_UP (TotalSize, PAGE_SIZE_4K) / PAGE_SIZE_4K;
        Status = PA_ALLOCATE (Pool->BaseAllocator, &Raw, Pages, PAGE_SIZE_4K);
    }

    if (FAILED (Status)) {
        goto Exit;
    }

    Header             = (POOL_HEADER*)Raw;
    Header->Magic      = POOL_HEADER_MAGIC;
    Header->CacheIndex = CacheIndex;
    Header->Size       = (UINT64)Size;

    UserPtr = (VOID*)(Header + 1);

    if (((Flags | Pool->Flags) & POOL_FLAGS_ZERO) != 0) {
        RtlZeroMemory (UserPtr, Size);
    }

    Pool->ActiveAllocations++;
    Pool->AllocatedBytes += Size;
    *Address              = UserPtr;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlFreePool (
    IN OUT POOL_ALLOCATOR* Pool,
    IN OUT VOID**          Address
    )
{
    STATUS       Status;
    POOL_HEADER* Header;
    UINTN        Size;
    UINT32       CacheIndex;
    VOID*        Raw;

    Status = STATUS_SUCCESS;

    if ((Pool == NULL) || (Address == NULL) || (*Address == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Pool->BaseAllocator == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    Status = PoolValidateHeader (*Address, &Header);
    if (FAILED (Status)) {
        goto Exit;
    }

    Size       = (UINTN)Header->Size;
    CacheIndex = Header->CacheIndex;

    if ((Pool->Flags & POOL_FLAGS_ZERO) != 0) {
        RtlZeroMemory (*Address, Size);
    }

    Header->Magic = 0;
    Raw           = (VOID*)Header;

    if (CacheIndex < POOL_CACHE_COUNT) {
        Status = RtlSlabFree (Pool->Caches[CacheIndex], SLAB_CACHE_FLAGS_NONE, &Raw);
    } else {
        UINTN TotalSize = Size + sizeof (POOL_HEADER);
        UINTN Pages     = ALIGN_UP (TotalSize, PAGE_SIZE_4K) / PAGE_SIZE_4K;

        Status = PA_FREE (Pool->BaseAllocator, &Raw, Pages, PAGE_SIZE_4K);
    }

    if (FAILED (Status)) {
        Header->Magic = POOL_HEADER_MAGIC;
        goto Exit;
    }

    Pool->ActiveAllocations--;
    Pool->AllocatedBytes -= Size;
    *Address              = NULL;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlReallocatePool (
    IN OUT POOL_ALLOCATOR* Pool,
    IN OUT VOID**          Address,
    IN     UINTN           NewSize,
    IN     UINTN           Flags
    )
{
    STATUS       Status;
    POOL_HEADER* Header;
    UINTN        OldSize;
    UINTN        NewTotal;
    BOOLEAN      ReuseInPlace;
    VOID*        NewPtr;
    VOID*        OldPtr;
    UINTN        CopySize;

    Status = STATUS_SUCCESS;
    NewPtr = NULL;

    if ((Pool == NULL) || (Address == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Pool->BaseAllocator == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    if (*Address == NULL) {
        if (NewSize == 0) {
            goto Exit;
        }

        Status = RtlAllocatePool (Pool, NewSize, Flags, Address);
        goto Exit;
    }

    if (NewSize == 0) {
        Status = RtlFreePool (Pool, Address);
        goto Exit;
    }

    Status = PoolValidateHeader (*Address, &Header);
    if (FAILED (Status)) {
        goto Exit;
    }

    if (NewSize > (UINTN_MAX - sizeof (POOL_HEADER))) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    OldSize      = (UINTN)Header->Size;
    NewTotal     = NewSize + sizeof (POOL_HEADER);
    ReuseInPlace = FALSE;

    if (Header->CacheIndex < POOL_CACHE_COUNT) {
        if ((NewTotal <= POOL_MAX_SLAB_SIZE) && (PoolSelectCacheIndex (NewTotal) == Header->CacheIndex)) {
            ReuseInPlace = TRUE;
        }
    } else if (Header->CacheIndex == POOL_LARGE_ALLOC) {
        if ((NewTotal > POOL_MAX_SLAB_SIZE) && (NewTotal <= (UINTN_MAX - (PAGE_SIZE_4K - 1)))) {
            UINTN OldPages = ALIGN_UP (OldSize + sizeof (POOL_HEADER), PAGE_SIZE_4K) / PAGE_SIZE_4K;
            UINTN NewPages = ALIGN_UP (NewTotal, PAGE_SIZE_4K) / PAGE_SIZE_4K;

            if (OldPages == NewPages) {
                ReuseInPlace = TRUE;
            }
        }
    }

    if (ReuseInPlace) {
        if ((NewSize > OldSize) && (((Flags | Pool->Flags) & POOL_FLAGS_ZERO) != 0)) {
            RtlZeroMemory ((UINT8*)(*Address) + OldSize, NewSize - OldSize);
        }

        Header->Size         = (UINT64)NewSize;
        Pool->AllocatedBytes = (Pool->AllocatedBytes - OldSize) + NewSize;
        goto Exit;
    }

    Status = RtlAllocatePool (Pool, NewSize, Flags, &NewPtr);
    if (FAILED (Status)) {
        goto Exit;
    }

    CopySize = MIN (OldSize, NewSize);
    Status   = RtlCopyMemory (NewPtr, NewSize, *Address, CopySize);
    if (FAILED (Status)) {
        RtlFreePool (Pool, &NewPtr);
        goto Exit;
    }

    OldPtr = *Address;
    Status = RtlFreePool (Pool, &OldPtr);
    if (FAILED (Status)) {
        RtlFreePool (Pool, &NewPtr);
        goto Exit;
    }

    *Address = NewPtr;

Exit:
    return Status;
}
