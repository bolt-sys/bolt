#include "runtime/memory/buddy_allocator.h"

#include "runtime/memory/memory.h"

STATUS
SYSAPI
BuddyAllocator_AllocatePages (
    IN  PAGE_ALLOCATOR* Self,
    OUT VOID**          Address,
    IN  UINTN           Pages,
    IN  UINTN           Align
    );

STATUS
SYSAPI
BuddyAllocator_FreePages (
    IN     PAGE_ALLOCATOR* Self,
    IN OUT VOID**          Address,
    IN     UINTN           Pages,
    IN     UINTN           Align
    );

// ------------------------------------------------------------ Bitmap Helpers

STATIC
UINTN
BuddyRegionFirstSlot (
    IN CONST BUDDY_REGION* Region,
    IN UINTN               Order
    )
{
    UINTN Shift     = 12U + Order;
    UINTN BlockSize = (UINTN)PAGE_SIZE_4K << Order;
    UINTN Mask      = BlockSize - 1;
    UINTN BaseSlot  = Region->UsableStart >> Shift;

    if ((Region->UsableStart & Mask) != 0) {
        BaseSlot++;
    }

    return BaseSlot;
}

STATIC
UINTN
BuddyRegionSlotCount (
    IN CONST BUDDY_REGION* Region,
    IN UINTN               Order
    )
{
    UINTN Shift     = 12U + Order;
    UINTN FirstSlot = BuddyRegionFirstSlot (Region, Order);
    UINTN LastSlot  = Region->UsableEnd >> Shift;

    return (LastSlot > FirstSlot) ? (LastSlot - FirstSlot) : 0;
}

STATIC
BOOLEAN
BuddyBitmapIndex (
    IN  CONST BUDDY_REGION* Region,
    IN  UINTN               Order,
    IN  UINTN               Addr,
    OUT UINTN*              BitIndex
    )
{
    UINTN Shift;
    UINTN BlockSize;
    UINTN Slot;
    UINTN FirstSlot;
    UINTN SlotCount;

    if (Order > BUDDY_MAX_ORDER) {
        return FALSE;
    }

    Shift     = 12U + Order;
    BlockSize = (UINTN)PAGE_SIZE_4K << Order;

    if (!IS_ALIGNED (Addr, BlockSize)) {
        return FALSE;
    }

    Slot      = Addr >> Shift;
    FirstSlot = BuddyRegionFirstSlot (Region, Order);
    SlotCount = BuddyRegionSlotCount (Region, Order);

    if ((Slot < FirstSlot) || ((Slot - FirstSlot) >= SlotCount)) {
        return FALSE;
    }

    *BitIndex = Region->OrderBitOffsets[Order] + (Slot - FirstSlot);
    return TRUE;
}

STATIC
BOOLEAN
BuddyBitmapIsSet (
    IN CONST BUDDY_REGION* Region,
    IN UINTN               Order,
    IN UINTN               Addr
    )
{
    UINTN BitIdx;

    if (!BuddyBitmapIndex (Region, Order, Addr, &BitIdx)) {
        return FALSE;
    }

    return BIT_IS_SET (Region->Bitmap[BitIdx / 8], BitIdx % 8) ? TRUE : FALSE;
}

STATIC
VOID
BuddyBitmapSet (
    IN OUT BUDDY_REGION* Region,
    IN     UINTN         Order,
    IN     UINTN         Addr
    )
{
    UINTN BitIdx;

    if (BuddyBitmapIndex (Region, Order, Addr, &BitIdx)) {
        BIT_SET (Region->Bitmap[BitIdx / 8], BitIdx % 8);
    }
}

STATIC
VOID
BuddyBitmapClear (
    IN OUT BUDDY_REGION* Region,
    IN     UINTN         Order,
    IN     UINTN         Addr
    )
{
    UINTN BitIdx;

    if (BuddyBitmapIndex (Region, Order, Addr, &BitIdx)) {
        BIT_CLEAR (Region->Bitmap[BitIdx / 8], BitIdx % 8);
    }
}

// --------------------------------------------------------- Free-List Helpers

STATIC
VOID
BuddyAddToFreeList (
    IN OUT BUDDY_ALLOCATOR* Allocator,
    IN     UINTN            Order,
    IN     BUDDY_NODE*      Node
    )
{
    BUDDY_NODE* Head = Allocator->FreeLists[Order];

    Node->Prev = NULL;
    Node->Next = Head;

    if (Head != NULL) {
        Head->Prev = Node;
    }

    Allocator->FreeLists[Order] = Node;
}

STATIC
VOID
BuddyRemoveFromFreeList (
    IN OUT BUDDY_ALLOCATOR* Allocator,
    IN     UINTN            Order,
    IN     BUDDY_NODE*      Node
    )
{
    BUDDY_NODE* Prev = Node->Prev;
    BUDDY_NODE* Next = Node->Next;

    if (Prev != NULL) {
        Prev->Next = Next;
    } else if (Allocator->FreeLists[Order] == Node) {
        Allocator->FreeLists[Order] = Next;
    }

    if (Next != NULL) {
        Next->Prev = Prev;
    }

    Node->Prev = NULL;
    Node->Next = NULL;
}

// ------------------------------------------------- Region & Coalescing Utils

STATIC
BUDDY_REGION*
BuddyFindRegionForAddress (
    IN BUDDY_ALLOCATOR* Allocator,
    IN UINTN            Addr
    )
{
    for (UINTN i = 0; i < Allocator->RegionCount; i++) {
        BUDDY_REGION* Region = &Allocator->Regions[i];

        if ((Addr >= Region->UsableStart) && (Addr < Region->UsableEnd)) {
            return Region;
        }
    }

    return NULL;
}

STATIC
BUDDY_REGION*
BuddyFindRegionForRange (
    IN BUDDY_ALLOCATOR* Allocator,
    IN UINTN            Start,
    IN UINTN            End
    )
{
    for (UINTN i = 0; i < Allocator->RegionCount; i++) {
        BUDDY_REGION* Region = &Allocator->Regions[i];

        if ((Start >= Region->UsableStart) && (End <= Region->UsableEnd)) {
            return Region;
        }
    }

    return NULL;
}

STATIC
UINTN
BuddyMaxOrderAt (
    IN UINTN Addr,
    IN UINTN RemainingBytes
    )
{
    UINTN Order = 0;

    while (Order < BUDDY_MAX_ORDER) {
        UINTN NextOrder = Order + 1;
        UINTN BlockSize = (UINTN)PAGE_SIZE_4K << NextOrder;

        if ((BlockSize > RemainingBytes) || !IS_ALIGNED (Addr, BlockSize)) {
            break;
        }

        Order = NextOrder;
    }

    return Order;
}

STATIC
VOID
BuddyInsertRange (
    IN OUT BUDDY_ALLOCATOR* Allocator,
    IN OUT BUDDY_REGION*    Region,
    IN     UINTN            Start,
    IN     UINTN            End
    )
{
    UINTN Cur = Start;

    while (Cur < End) {
        UINTN Order     = BuddyMaxOrderAt (Cur, End - Cur);
        UINTN BlockSize = (UINTN)PAGE_SIZE_4K << Order;

        BuddyAddToFreeList (Allocator, Order, (BUDDY_NODE*)Cur);
        BuddyBitmapSet (Region, Order, Cur);

        Cur += BlockSize;
    }
}

STATIC
BOOLEAN
BuddyIsFreeOrAncestorFree (
    IN CONST BUDDY_REGION* Region,
    IN UINTN               Addr,
    IN UINTN               Order
    )
{
    for (UINTN o = Order; o <= BUDDY_MAX_ORDER; o++) {
        UINTN BlockSize   = (UINTN)PAGE_SIZE_4K << o;
        UINTN AlignedAddr = ALIGN_DOWN (Addr, BlockSize);

        if ((AlignedAddr < Region->UsableStart) ||
            (AlignedAddr >= Region->UsableEnd) ||
            (BlockSize > (Region->UsableEnd - AlignedAddr)))
        {
            break;
        }

        if (BuddyBitmapIsSet (Region, o, AlignedAddr)) {
            return TRUE;
        }
    }

    return FALSE;
}

STATIC
VOID
BuddyFreeBlockAndCoalesce (
    IN OUT BUDDY_ALLOCATOR* Allocator,
    IN OUT BUDDY_REGION*    Region,
    IN     UINTN            Addr,
    IN     UINTN            Order
    )
{
    while (Order < BUDDY_MAX_ORDER) {
        UINTN BlockSize = (UINTN)PAGE_SIZE_4K << Order;
        UINTN BuddyAddr = Addr ^ BlockSize;

        if ((BuddyAddr < Region->UsableStart) ||
            (BuddyAddr >= Region->UsableEnd) ||
            (BlockSize > (Region->UsableEnd - BuddyAddr)))
        {
            break;
        }

        if (!BuddyBitmapIsSet (Region, Order, BuddyAddr)) {
            break;
        }

        BuddyRemoveFromFreeList (Allocator, Order, (BUDDY_NODE*)BuddyAddr);
        BuddyBitmapClear (Region, Order, BuddyAddr);

        if (BuddyAddr < Addr) {
            Addr = BuddyAddr;
        }

        Order++;
    }

    BuddyAddToFreeList (Allocator, Order, (BUDDY_NODE*)Addr);
    BuddyBitmapSet (Region, Order, Addr);
}

STATIC
BOOLEAN
BuddyIsValidAlignment (
    IN UINTN Align
    )
{
    return ((Align == PAGE_SIZE_4K) || (Align == PAGE_SIZE_2M) || (Align == PAGE_SIZE_1G)) ? TRUE : FALSE;
}

// ---------------------------------------------------------------- Public API

STATUS
SYSAPI
RtlBuddyAllocatorInitialize (
    IN OUT BUDDY_ALLOCATOR* BuddyAllocator
    )
{
    STATUS Status;

    Status = STATUS_SUCCESS;

    if (BuddyAllocator == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    RtlZeroMemory (BuddyAllocator, sizeof (*BuddyAllocator));

    BuddyAllocator->AllocatePages = BuddyAllocator_AllocatePages;
    BuddyAllocator->FreePages     = BuddyAllocator_FreePages;

Exit:
    return Status;
}

STATUS
SYSAPI
RtlBuddyAllocatorAddRegion (
    IN OUT BUDDY_ALLOCATOR* BuddyAllocator,
    IN     UINTN            Base,
    IN     UINTN            Length
    )
{
    STATUS        Status;
    UINTN         RawStart;
    UINTN         RawEnd;
    UINTN         RawPages;
    UINTN         MaxBits;
    UINTN         MetaBytes;
    UINTN         MetaPages;
    UINTN         UsablePages;
    UINTN         UsableStart;
    UINTN         UsableEnd;
    UINTN         Offset;
    BUDDY_REGION* Region;

    Status = STATUS_SUCCESS;

    if ((BuddyAllocator == NULL) || (Length == 0)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (BuddyAllocator->AllocatePages == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    if (BuddyAllocator->RegionCount >= BUDDY_MAXIMUM_REGIONS) {
        Status = STATUS_OUT_OF_RESOURCES;
        goto Exit;
    }

    if ((Length > (UINTN_MAX - Base)) || (Base > (UINTN_MAX - (PAGE_SIZE_4K - 1)))) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    RawStart = ALIGN_UP (Base, PAGE_SIZE_4K);
    RawEnd   = ALIGN_DOWN (Base + Length, PAGE_SIZE_4K);

    // Never allow address 0 (NULL page) to be allocated.
    if (RawStart == 0) {
        if (RawEnd <= PAGE_SIZE_4K) {
            Status = STATUS_BUFFER_TOO_SMALL;
            goto Exit;
        }

        RawStart += PAGE_SIZE_4K;
    }

    if (RawStart >= RawEnd) {
        Status = STATUS_BUFFER_TOO_SMALL;
        goto Exit;
    }

    for (UINTN i = 0; i < BuddyAllocator->RegionCount; i++) {
        CONST BUDDY_REGION* Existing = &BuddyAllocator->Regions[i];

        if ((RawStart < Existing->RawEnd) && (Existing->RawStart < RawEnd)) {
            Status = STATUS_ALREADY_EXISTS;
            goto Exit;
        }
    }

    RawPages = (RawEnd - RawStart) / PAGE_SIZE_4K;
    if (RawPages < 2) {
        Status = STATUS_BUFFER_TOO_SMALL;
        goto Exit;
    }

    if (RawPages > (UINTN_MAX / 2)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    MaxBits   = RawPages * 2;
    MetaBytes = (MaxBits + 7) / 8;
    MetaPages = ALIGN_UP (MetaBytes, PAGE_SIZE_4K) / PAGE_SIZE_4K;

    if (MetaPages >= RawPages) {
        Status = STATUS_BUFFER_TOO_SMALL;
        goto Exit;
    }

    UsablePages = RawPages - MetaPages;
    UsableStart = RawStart;
    UsableEnd   = RawEnd - (MetaPages * PAGE_SIZE_4K);

    Region              = &BuddyAllocator->Regions[BuddyAllocator->RegionCount];
    Region->RawStart    = RawStart;
    Region->RawEnd      = RawEnd;
    Region->UsableStart = UsableStart;
    Region->UsableEnd   = UsableEnd;
    Region->Bitmap      = (UINT8*)UsableEnd;

    Offset = 0;
    for (UINTN o = 0; o < BUDDY_ORDER_COUNT; o++) {
        Region->OrderBitOffsets[o] = Offset;
        Offset                    += BuddyRegionSlotCount (Region, o);
    }

    Region->TotalBits = Offset;

    if (Region->TotalBits > 0) {
        RtlZeroMemory (Region->Bitmap, (Region->TotalBits + 7) / 8);
    }

    BuddyInsertRange (BuddyAllocator, Region, UsableStart, UsableEnd);

    BuddyAllocator->RegionCount++;
    BuddyAllocator->TotalPages    += UsablePages;
    BuddyAllocator->FreePageCount += UsablePages;

Exit:
    return Status;
}

STATUS
SYSAPI
BuddyAllocator_AllocatePages (
    IN  PAGE_ALLOCATOR* Self,
    OUT VOID**          Address,
    IN  UINTN           Pages,
    IN  UINTN           Align
    )
{
    STATUS           Status;
    BUDDY_ALLOCATOR* Allocator;
    UINTN            PagesPerAlign;
    UINTN            TotalPages;
    UINTN            TargetOrder;
    UINTN            FoundOrder;
    BUDDY_NODE*      Node;
    BUDDY_REGION*    Region;
    UINTN            BlockAddr;
    UINTN            BlockEnd;
    UINTN            AllocEnd;

    Status = STATUS_SUCCESS;

    if (Self == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    if ((Address == NULL) || (Pages == 0)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!BuddyIsValidAlignment (Align)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    *Address = NULL;

    Allocator     = (BUDDY_ALLOCATOR*)Self;
    PagesPerAlign = Align / PAGE_SIZE_4K;

    if (Pages > (UINTN_MAX / PagesPerAlign)) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    TotalPages = Pages * PagesPerAlign;

    if (TotalPages > ((UINTN)1 << BUDDY_MAX_ORDER)) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    TargetOrder = 0;
    while (((UINTN)1 << TargetOrder) < TotalPages) {
        TargetOrder++;
    }

    FoundOrder = TargetOrder;
    while ((FoundOrder <= BUDDY_MAX_ORDER) && (Allocator->FreeLists[FoundOrder] == NULL)) {
        FoundOrder++;
    }

    if (FoundOrder > BUDDY_MAX_ORDER) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    Node      = Allocator->FreeLists[FoundOrder];
    BlockAddr = (UINTN)Node;
    Region    = BuddyFindRegionForAddress (Allocator, BlockAddr);

    if (Region == NULL) {
        Status = STATUS_INVALID_STATE;
        goto Exit;
    }

    BuddyRemoveFromFreeList (Allocator, FoundOrder, Node);
    BuddyBitmapClear (Region, FoundOrder, BlockAddr);

    AllocEnd = BlockAddr + (TotalPages * PAGE_SIZE_4K);
    BlockEnd = BlockAddr + ((UINTN)PAGE_SIZE_4K << FoundOrder);

    if (AllocEnd < BlockEnd) {
        BuddyInsertRange (Allocator, Region, AllocEnd, BlockEnd);
    }

    Allocator->FreePageCount -= TotalPages;
    *Address                  = (VOID*)BlockAddr;

Exit:
    if ((Status != STATUS_SUCCESS) && (Address != NULL)) {
        *Address = NULL;
    }

    return Status;
}

STATUS
SYSAPI
BuddyAllocator_FreePages (
    IN     PAGE_ALLOCATOR* Self,
    IN OUT VOID**          Address,
    IN     UINTN           Pages,
    IN     UINTN           Align
    )
{
    STATUS           Status;
    BUDDY_ALLOCATOR* Allocator;
    UINTN            PagesPerAlign;
    UINTN            TotalPages;
    UINTN            TotalBytes;
    UINTN            Addr;
    UINTN            End;
    BUDDY_REGION*    Region;
    UINTN            Cur;

    Status = STATUS_SUCCESS;

    if (Self == NULL) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    if ((Address == NULL) || (Pages == 0)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!BuddyIsValidAlignment (Align)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (*Address == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    Addr = (UINTN)(*Address);

    if (!IS_ALIGNED (Addr, Align)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    Allocator     = (BUDDY_ALLOCATOR*)Self;
    PagesPerAlign = Align / PAGE_SIZE_4K;

    if (Pages > (UINTN_MAX / PagesPerAlign)) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    TotalPages = Pages * PagesPerAlign;

    if (TotalPages > (UINTN_MAX / PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    TotalBytes = TotalPages * PAGE_SIZE_4K;

    if (TotalBytes > (UINTN_MAX - Addr)) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    End    = Addr + TotalBytes;
    Region = BuddyFindRegionForRange (Allocator, Addr, End);

    if (Region == NULL) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    // Pre-validate that no chunk in the range is already free (or covered by a free ancestor).
    Cur = Addr;
    while (Cur < End) {
        UINTN Order     = BuddyMaxOrderAt (Cur, End - Cur);
        UINTN BlockSize = (UINTN)PAGE_SIZE_4K << Order;

        if (BuddyIsFreeOrAncestorFree (Region, Cur, Order)) {
            Status = STATUS_INVALID_ADDRESS;
            goto Exit;
        }

        Cur += BlockSize;
    }

    // Free and coalesce each maximal naturally-aligned chunk.
    Cur = Addr;
    while (Cur < End) {
        UINTN Order     = BuddyMaxOrderAt (Cur, End - Cur);
        UINTN BlockSize = (UINTN)PAGE_SIZE_4K << Order;

        BuddyFreeBlockAndCoalesce (Allocator, Region, Cur, Order);

        Cur += BlockSize;
    }

    Allocator->FreePageCount += TotalPages;
    *Address                  = NULL;

Exit:
    return Status;
}
