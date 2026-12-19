#include "runtime/memory/virtual_allocator.h"

#include "runtime/memory/memory.h"

// ------------------------------------------------------------------ Helpers

STATIC
BOOLEAN
VmIsPowerOfTwo (
    IN UINTN Value
    )
{
    return ((Value != 0) && ((Value & (Value - 1)) == 0)) ? TRUE : FALSE;
}

STATIC
VIRTUAL_REGION*
VmFindByBase (
    IN CONST VIRTUAL_ALLOCATOR* Allocator,
    IN UINTN                    BaseAddress
    )
{
    for (VIRTUAL_REGION* Curr = Allocator->Head; Curr != NULL; Curr = Curr->Next) {
        if (Curr->Base == BaseAddress) {
            return Curr;
        }

        if (Curr->Base > BaseAddress) {
            break;
        }
    }

    return NULL;
}

STATIC
VOID
VmInsertBefore (
    IN OUT VIRTUAL_ALLOCATOR* Allocator,
    IN     VIRTUAL_REGION*    NextNode,
    IN     VIRTUAL_REGION*    Node
    )
{
    if (NextNode == NULL) {
        // Append to tail.
        Node->Prev = Allocator->Tail;
        Node->Next = NULL;

        if (Allocator->Tail != NULL) {
            Allocator->Tail->Next = Node;
        } else {
            Allocator->Head = Node;
        }

        Allocator->Tail = Node;
    } else {
        // Insert before NextNode.
        Node->Prev     = NextNode->Prev;
        Node->Next     = NextNode;
        NextNode->Prev = Node;

        if (Node->Prev != NULL) {
            Node->Prev->Next = Node;
        } else {
            Allocator->Head = Node;
        }
    }

    Allocator->RegionCount++;
    Allocator->ReservedBytes += (Node->End - Node->Base);
}

STATIC
VOID
VmRemoveNode (
    IN OUT VIRTUAL_ALLOCATOR* Allocator,
    IN     VIRTUAL_REGION*    Node
    )
{
    VIRTUAL_REGION* Prev = Node->Prev;
    VIRTUAL_REGION* Next = Node->Next;

    if (Prev != NULL) {
        Prev->Next = Next;
    } else {
        Allocator->Head = Next;
    }

    if (Next != NULL) {
        Next->Prev = Prev;
    } else {
        Allocator->Tail = Prev;
    }

    Node->Prev = NULL;
    Node->Next = NULL;

    Allocator->RegionCount--;
    Allocator->ReservedBytes -= (Node->End - Node->Base);
}

// ---------------------------------------------------------------- Public API

STATUS
SYSAPI
RtlVirtualAllocatorInitialize (
    OUT VIRTUAL_ALLOCATOR* Allocator,
    IN  PAGE_ALLOCATOR*    BaseAllocator,
    IN  UINTN              RangeStart,
    IN  UINTN              RangeEnd
    )
{
    STATUS Status;

    Status = STATUS_SUCCESS;

    if ((Allocator == NULL) || (BaseAllocator == NULL) || (RangeStart >= RangeEnd)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!IS_ALIGNED (RangeStart, PAGE_SIZE_4K) || !IS_ALIGNED (RangeEnd, PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    RtlZeroMemory (Allocator, sizeof (*Allocator));

    Status = RtlCreateSlabCache (
               &Allocator->NodeCache,
               BaseAllocator,
               sizeof (VIRTUAL_REGION),
               SLAB_CACHE_FLAGS_ZERO,
               NULL,
               NULL
               );
    if (FAILED (Status)) {
        RtlZeroMemory (Allocator, sizeof (*Allocator));
        goto Exit;
    }

    Allocator->RangeStart = RangeStart;
    Allocator->RangeEnd   = RangeEnd;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlVirtualAllocatorDestroy (
    IN OUT VIRTUAL_ALLOCATOR* Allocator
    )
{
    STATUS Status;

    Status = STATUS_SUCCESS;

    if (Allocator == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Allocator->NodeCache == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    Status = RtlDestroySlabCache (&Allocator->NodeCache);
    if (FAILED (Status)) {
        goto Exit;
    }

    RtlZeroMemory (Allocator, sizeof (*Allocator));

Exit:
    return Status;
}

STATUS
SYSAPI
RtlVirtualReserve (
    IN OUT VIRTUAL_ALLOCATOR* Allocator,
    IN     UINTN              Size,
    IN     UINTN              Align,
    IN     UINTN              Flags,
    IN     VM_REGION_TYPE     Type,
    OUT    UINTN*             BaseAddress
    )
{
    STATUS          Status;
    UINTN           AlignedSize;
    UINTN           Candidate;
    UINTN           FoundBase;
    VIRTUAL_REGION* InsertBefore;
    VIRTUAL_REGION* Node;
    BOOLEAN         Found;

    Status       = STATUS_SUCCESS;
    FoundBase    = 0;
    InsertBefore = NULL;
    Node         = NULL;
    Found        = FALSE;

    if ((Allocator == NULL) || (BaseAddress == NULL) || (Size == 0)) {
        if (BaseAddress != NULL) {
            *BaseAddress = 0;
        }

        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    *BaseAddress = 0;

    if (Allocator->NodeCache == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    if (Align == 0) {
        Align = PAGE_SIZE_4K;
    }

    if ((Align < PAGE_SIZE_4K) || !VmIsPowerOfTwo (Align)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (Size > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    AlignedSize = ALIGN_UP (Size, PAGE_SIZE_4K);
    Candidate   = Allocator->RangeStart;

    for (VIRTUAL_REGION* Curr = Allocator->Head; Curr != NULL; Curr = Curr->Next) {
        if (Candidate <= Curr->Base) {
            if (Candidate <= (UINTN_MAX - (Align - 1))) {
                UINTN AlignedStart = ALIGN_UP (Candidate, Align);

                if ((AlignedStart <= Curr->Base) && (AlignedSize <= (Curr->Base - AlignedStart))) {
                    FoundBase    = AlignedStart;
                    InsertBefore = Curr;
                    Found        = TRUE;
                    break;
                }
            }
        }

        Candidate = Curr->End;
    }

    if (!Found) {
        if (Candidate <= (UINTN_MAX - (Align - 1))) {
            UINTN AlignedStart = ALIGN_UP (Candidate, Align);

            if ((AlignedStart <= Allocator->RangeEnd) && (AlignedSize <= (Allocator->RangeEnd - AlignedStart))) {
                FoundBase    = AlignedStart;
                InsertBefore = NULL;
                Found        = TRUE;
            }
        }
    }

    if (!Found) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    Status = RtlSlabAllocate (Allocator->NodeCache, SLAB_CACHE_FLAGS_ZERO, (VOID**)&Node);
    if (FAILED (Status)) {
        goto Exit;
    }

    Node->Base  = FoundBase;
    Node->End   = FoundBase + AlignedSize;
    Node->Flags = Flags;
    Node->Type  = Type;

    VmInsertBefore (Allocator, InsertBefore, Node);
    *BaseAddress = FoundBase;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlVirtualReserveAt (
    IN OUT VIRTUAL_ALLOCATOR* Allocator,
    IN     UINTN              BaseAddress,
    IN     UINTN              Size,
    IN     UINTN              Flags,
    IN     VM_REGION_TYPE     Type
    )
{
    STATUS          Status;
    UINTN           AlignedSize;
    UINTN           EndAddress;
    VIRTUAL_REGION* InsertBefore;
    VIRTUAL_REGION* Node;

    Status       = STATUS_SUCCESS;
    InsertBefore = NULL;
    Node         = NULL;

    if ((Allocator == NULL) || (Size == 0)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Allocator->NodeCache == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    if (!IS_ALIGNED (BaseAddress, PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (Size > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    AlignedSize = ALIGN_UP (Size, PAGE_SIZE_4K);

    if ((BaseAddress < Allocator->RangeStart) ||
        (BaseAddress >= Allocator->RangeEnd) ||
        (AlignedSize > (Allocator->RangeEnd - BaseAddress)))
    {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    EndAddress = BaseAddress + AlignedSize;

    for (VIRTUAL_REGION* Curr = Allocator->Head; Curr != NULL; Curr = Curr->Next) {
        if (EndAddress <= Curr->Base) {
            InsertBefore = Curr;
            break;
        }

        if ((BaseAddress < Curr->End) && (Curr->Base < EndAddress)) {
            Status = STATUS_ALREADY_EXISTS;
            goto Exit;
        }
    }

    Status = RtlSlabAllocate (Allocator->NodeCache, SLAB_CACHE_FLAGS_ZERO, (VOID**)&Node);
    if (FAILED (Status)) {
        goto Exit;
    }

    Node->Base  = BaseAddress;
    Node->End   = EndAddress;
    Node->Flags = Flags;
    Node->Type  = Type;

    VmInsertBefore (Allocator, InsertBefore, Node);

Exit:
    return Status;
}

STATUS
SYSAPI
RtlVirtualFindRegion (
    IN  CONST VIRTUAL_ALLOCATOR* Allocator,
    IN  UINTN                    Address,
    OUT VIRTUAL_REGION**         RegionOut
    )
{
    STATUS Status;

    Status = STATUS_SUCCESS;

    if ((Allocator == NULL) || (RegionOut == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    *RegionOut = NULL;

    if (Allocator->NodeCache == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    for (VIRTUAL_REGION* Curr = Allocator->Head; Curr != NULL; Curr = Curr->Next) {
        if ((Address >= Curr->Base) && (Address < Curr->End)) {
            *RegionOut = Curr;
            goto Exit;
        }

        if (Curr->Base > Address) {
            break;
        }
    }

    Status = STATUS_NOT_FOUND;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlVirtualProtect (
    IN OUT VIRTUAL_ALLOCATOR* Allocator,
    IN     UINTN              BaseAddress,
    IN     UINTN              Size,
    IN     UINTN              NewFlags
    )
{
    STATUS          Status;
    VIRTUAL_REGION* Region;

    Status = STATUS_SUCCESS;

    if (Allocator == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Allocator->NodeCache == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    Region = VmFindByBase (Allocator, BaseAddress);
    if (Region == NULL) {
        Status = STATUS_NOT_FOUND;
        goto Exit;
    }

    if (Size != 0) {
        if (Size > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
            Status = STATUS_INVALID_PARAMETER;
            goto Exit;
        }

        if (ALIGN_UP (Size, PAGE_SIZE_4K) != (Region->End - Region->Base)) {
            Status = STATUS_INVALID_PARAMETER;
            goto Exit;
        }
    }

    Region->Flags = NewFlags;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlVirtualRelease (
    IN OUT          VIRTUAL_ALLOCATOR* Allocator,
    IN              UINTN              BaseAddress,
    OUT OPTIONAL    UINTN*             ReleasedSize,
    OUT OPTIONAL    VM_REGION_TYPE*    ReleasedType
    )
{
    STATUS          Status;
    VIRTUAL_REGION* Region;
    UINTN           RegionSize;
    VM_REGION_TYPE  RegionType;

    Status = STATUS_SUCCESS;

    if (Allocator == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Allocator->NodeCache == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    Region = VmFindByBase (Allocator, BaseAddress);
    if (Region == NULL) {
        Status = STATUS_NOT_FOUND;
        goto Exit;
    }

    RegionSize = Region->End - Region->Base;
    RegionType = Region->Type;

    VmRemoveNode (Allocator, Region);

    Status = RtlSlabFree (Allocator->NodeCache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Region);
    if (FAILED (Status)) {
        goto Exit;
    }

    if (ReleasedSize != NULL) {
        *ReleasedSize = RegionSize;
    }

    if (ReleasedType != NULL) {
        *ReleasedType = RegionType;
    }

Exit:
    return Status;
}
