#include "runtime/memory/slab_internal.h"

#include "runtime/memory/memory.h"

STATIC
VOID
CalculateSlabPages (
    IN  CONST SLAB_CACHE* Cache,
    OUT UINTN*            SlabPages,
    OUT UINTN*            SlabDataPages
    )
{
    UINTN FreeMapBytes;

    FreeMapBytes   = (Cache->ObjectCount + 7) / 8;
    *SlabPages     = ALIGN_UP (sizeof (SLAB) + FreeMapBytes, PAGE_SIZE_4K) / PAGE_SIZE_4K;
    *SlabDataPages = ALIGN_UP (Cache->ObjectSize * Cache->ObjectCount, PAGE_SIZE_4K) / PAGE_SIZE_4K;
}

STATUS
SYSAPI
AllocateEmptySlab (
    IN OUT SLAB_CACHE* Cache
    )
{
    STATUS Status;
    UINTN  SlabPages;
    UINTN  SlabDataPages;
    SLAB*  Slab;

    Status = STATUS_SUCCESS;

    if (Cache == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    //
    // Allocate a new slab, we can just use the remaining page space of the
    // slab for the free map, since the slab itself is tiny.
    //
    CalculateSlabPages (Cache, &SlabPages, &SlabDataPages);

    if (SlabPages > (UINTN_MAX - SlabDataPages)) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    Status = PA_ALLOCATE (Cache->BaseAllocator, (VOID**)&Slab, SlabPages + SlabDataPages, PAGE_SIZE_4K);
    if (FAILED (Status)) {
        goto Exit;
    }

    // it is not guaranteed that PA_ALLOCATE will zero the memory
    RtlZeroMemory (Slab, sizeof (SLAB));

    Slab->FreeMap    = (UINT8*)(Slab + 1);
    Slab->FreeMapEnd = ((UINT8*)Slab) + (SlabPages * PAGE_SIZE_4K);
    Slab->Data       = (VOID*)Slab->FreeMapEnd;
    Slab->DataEnd    = (VOID*)(((UINT8*)Slab->Data) + (SlabDataPages * PAGE_SIZE_4K));

    // Mark the whole free map as full
    RtlFillMemory (Slab->FreeMap, Slab->FreeMapEnd - Slab->FreeMap, 0xFF);

    // Mark all objects as free
    for (UINTN i = 0; i < Cache->ObjectCount; i++) {
        BIT_CLEAR (Slab->FreeMap[i / 8], i % 8);
    }

    Slab->FreeCount = Cache->ObjectCount;

    Slab->Cache = Cache;
    MoveSlabToList (Slab, &Cache->Empty);

Exit:
    return Status;
}

/**
 * @brief Destroys a slab.
 *
 * @note This function will destroy the slab and free the memory used by it
 *       but it will not remove itself from the list it is in, thus the caller
 *       must ensure that the slab is removed from the list before calling this
 *
 * @param[in,out] Slab The slab to destroy.
 *
 * @return STATUS_SUCCESS on success.
 **/
STATUS
SYSAPI
DestroySlab (
    IN OUT SLAB* Slab
    )
{
    STATUS      Status;
    UINTN       SlabPages;
    UINTN       SlabDataPages;
    SLAB_CACHE* Cache;

    Status = STATUS_SUCCESS;

    if ((Slab == NULL) || (Slab->Cache == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    Cache = Slab->Cache;

    CalculateSlabPages (Cache, &SlabPages, &SlabDataPages);

    //
    // Destroy all objects inside
    //
    for (UINTN i = 0; i < Cache->ObjectCount; i++) {
        Status = FreeObjectInSlab (Slab, Cache->Flags | INTERNAL_SLAB_ALLOCATOR_FLAGS_DO_NOT_REMOVE_FROM_LIST, i);
        if (FAILED (Status)) {
            goto Exit;
        }
    }

    //
    // Remove ourselves from the list
    //
    if (Slab->Prev != NULL) {
        Slab->Prev->Next = Slab->Next;
    } else if (Cache->Empty == Slab) {
        Cache->Empty = Slab->Next;
    } else if (Cache->Partial == Slab) {
        Cache->Partial = Slab->Next;
    } else if (Cache->Full == Slab) {
        Cache->Full = Slab->Next;
    }

    if (Slab->Next != NULL) {
        Slab->Next->Prev = Slab->Prev;
    }

    Slab->Prev = NULL;
    Slab->Next = NULL;

    //
    // Free the slab
    //
    Status = PA_FREE (Cache->BaseAllocator, (VOID**)&Slab, SlabPages + SlabDataPages, PAGE_SIZE_4K);
    if (FAILED (Status)) {
        goto Exit;
    }

Exit:
    return Status;
}

/**
 * @brief Moves a slab from one list to another.
 *
 * @param[in,out] Slab The slab to move.
 * @param[in,out] List The list to move the slab to.
 *
 * @return STATUS_SUCCESS on success.
 */
STATUS
SYSAPI
MoveSlabToList (
    IN OUT SLAB*  Slab,
    IN OUT SLAB** List
    )
{
    STATUS Status;
    SLAB*  Prev;
    SLAB*  Next;

    Status = STATUS_SUCCESS;

    if ((Slab == NULL) || (List == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    //
    // We first need to remove the slab from its current list.
    // Save Prev and Next before mutating Slab links.
    //
    Prev = Slab->Prev;
    Next = Slab->Next;

    if (Prev != NULL) {
        Prev->Next = Next;
    } else if (Slab->Cache != NULL) {
        if (Slab->Cache->Empty == Slab) {
            Slab->Cache->Empty = Next;
        } else if (Slab->Cache->Partial == Slab) {
            Slab->Cache->Partial = Next;
        } else if (Slab->Cache->Full == Slab) {
            Slab->Cache->Full = Next;
        }
    }

    if (Next != NULL) {
        Next->Prev = Prev;
    }

    //
    // Now we can add it to the new list
    //
    Slab->Prev = NULL;
    Slab->Next = *List;
    if (*List != NULL) {
        (*List)->Prev = Slab;
    }

    *List = Slab;

Exit:
    return Status;
}

STATUS
SYSAPI
FindSlabForAllocation (
    IN SLAB_CACHE* Cache,
    OUT SLAB**     Slab
    )
{
    STATUS Status;
    SLAB*  CurrentSlab;

    Status = STATUS_SUCCESS;

    if ((Cache == NULL) || (Slab == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    //
    // Check partial slabs first
    //
    CurrentSlab = Cache->Partial;
    if (CurrentSlab != NULL) {
        *Slab = CurrentSlab;
        goto Exit;
    }

    //
    // Check empty slabs next
    //
    CurrentSlab = Cache->Empty;
    if (CurrentSlab != NULL) {
        *Slab = CurrentSlab;
        goto Exit;
    }

    //
    // uh oh, no slabs found
    //
    Status = STATUS_NOT_FOUND;

Exit:
    return Status;
}

/**
 * @brief Find an empty object in a slab
 *
 * @param[in]  Slab   The slab to search
 * @param[out] Bit    The bit of the object within the free map
 *
 * @return STATUS_SUCCESS              The search was successful
 * @return STATUS_INVALID_PARAMETER    Slab or Object is NULL
 * @return STATUS_NOT_FOUND            No empty object was found
 **/
STATUS
SYSAPI
FindEmptyObjectInSlab (
    IN  SLAB*  Slab,
    OUT UINTN* Bit
    )
{
    STATUS Status;
    UINTN  i;

    Status = STATUS_SUCCESS;

    if ((Slab == NULL) || (Bit == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    //
    // Search the free map for an empty object
    //
    for (i = 0; i < Slab->Cache->ObjectCount; i++) {
        if (BIT_IS_CLEAR (Slab->FreeMap[i / 8], i % 8)) {
            *Bit = i;
            goto Exit;
        }
    }

    //
    // This should never happen
    //
    Status = STATUS_NOT_FOUND;

Exit:
    return Status;
}

/**
 * @brief Allocate an object from a slab
 *
 * @param[in]  Slab   The slab to allocate from
 * @param[in]  Flags  The flags for the allocation
 * @param[out] Object The object to allocate
 *
 * @return STATUS_SUCCESS              The allocation was successful
 * @return STATUS_INVALID_PARAMETER    Object or Slab is NULL
 * @return STATUS_OUT_OF_MEMORY        The slab is full
 *
 **/
STATUS
SYSAPI
AllocateObjectFromSlab (
    IN  SLAB*  Slab,
    IN  UINTN  Flags,
    OUT VOID** Object
    )
{
    STATUS Status;
    UINTN  Bit;
    UINTN  EffectiveFlags;

    Status = STATUS_SUCCESS;

    if ((Slab == NULL) || (Object == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    *Object = NULL;

    if (Slab->Cache == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Slab->FreeCount == 0) {
        // we can just skip the whole search if the slab is full
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    //
    // Find an empty object
    //
    Status = FindEmptyObjectInSlab (Slab, &Bit);
    if (FAILED (Status)) {
        goto Exit;
    }

    //
    // Mark the object as used
    //
    BIT_SET (Slab->FreeMap[Bit / 8], Bit % 8);
    Slab->FreeCount--;

    //
    // Calculate the address of the object
    //
    *Object = (VOID*)((UINTN)Slab->Data + (Bit * Slab->Cache->ObjectSize));

    //
    // Set up the object
    //
    EffectiveFlags = (Flags | Slab->Cache->Flags) & ~INTERNAL_SLAB_ALLOCATOR_FLAGS_DO_NOT_REMOVE_FROM_LIST;
    Status         = Slab->Cache->Ctor (*Object, Slab->Cache, EffectiveFlags);
    if (FAILED (Status)) {
        BIT_CLEAR (Slab->FreeMap[Bit / 8], Bit % 8);
        Slab->FreeCount++;
        *Object = NULL;
        goto Exit;
    }

    //
    // Move into the appropriate list
    //
    if (Slab->FreeCount == 0) {
        MoveSlabToList (Slab, &Slab->Cache->Full);
    } else {
        MoveSlabToList (Slab, &Slab->Cache->Partial);
    }

Exit:
    return Status;
}

STATUS
SYSAPI
FindSlabForObject (
    IN SLAB_CACHE* Cache,
    IN VOID*       Object,
    OUT SLAB**     Slab,
    OUT UINTN*     Bit
    )
{
    STATUS Status;
    SLAB*  CurrentSlab;
    UINTN  ObjAddr;
    UINTN  DataSpan;

    Status = STATUS_SUCCESS;

    if ((Cache == NULL) || (Object == NULL) || (Slab == NULL) || (Bit == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    ObjAddr  = (UINTN)Object;
    DataSpan = Cache->ObjectCount * Cache->ObjectSize;

    //
    // Search the partial slabs first
    //
    CurrentSlab = Cache->Partial;
    while (CurrentSlab != NULL) {
        UINTN DataStart = (UINTN)CurrentSlab->Data;
        UINTN DataLimit = DataStart + DataSpan;

        // Check if the object is within the active slab object range
        if ((ObjAddr >= DataStart) && (ObjAddr < DataLimit)) {
            UINTN Offset = ObjAddr - DataStart;

            if ((Offset % Cache->ObjectSize) != 0) {
                Status = STATUS_INVALID_ALIGNMENT;
                goto Exit;
            }

            *Slab = CurrentSlab; // Found it!
            *Bit  = Offset / Cache->ObjectSize;
            goto Exit;
        }

        CurrentSlab = CurrentSlab->Next; // Keep searching
    }

    //
    // Search the full slabs next
    //
    CurrentSlab = Cache->Full;

    while (CurrentSlab != NULL) {
        UINTN DataStart = (UINTN)CurrentSlab->Data;
        UINTN DataLimit = DataStart + DataSpan;

        // Check if the object is within the active slab object range
        if ((ObjAddr >= DataStart) && (ObjAddr < DataLimit)) {
            UINTN Offset = ObjAddr - DataStart;

            if ((Offset % Cache->ObjectSize) != 0) {
                Status = STATUS_INVALID_ALIGNMENT;
                goto Exit;
            }

            *Slab = CurrentSlab; // Found it!
            *Bit  = Offset / Cache->ObjectSize;
            goto Exit;
        }

        CurrentSlab = CurrentSlab->Next; // Keep searching
    }

    //
    // uh oh, no slabs found
    //
    Status = STATUS_NOT_FOUND;

Exit:
    return Status;
}

STATUS
SYSAPI
FreeObjectInSlab (
    IN OUT SLAB* Slab,
    IN     UINTN Flags,
    IN     UINTN Bit
    )
{
    STATUS Status;
    UINTN  EffectiveFlags;

    Status = STATUS_SUCCESS;

    if ((Slab == NULL) || (Slab->Cache == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (Bit >= Slab->Cache->ObjectCount) {
        Status = STATUS_OUT_OF_BOUNDS;
        goto Exit;
    }

    //
    // Check if the object is already free
    //
    if (BIT_IS_CLEAR (Slab->FreeMap[Bit / 8], Bit % 8)) {
        goto Exit; // No need to error out, this is a valid case
    }

    //
    // Call the destructor before marking the slot free
    //
    EffectiveFlags = (Flags | Slab->Cache->Flags) & ~INTERNAL_SLAB_ALLOCATOR_FLAGS_DO_NOT_REMOVE_FROM_LIST;
    Status         = Slab->Cache->Dtor ((VOID*)((UINTN)Slab->Data + (Bit * Slab->Cache->ObjectSize)), Slab->Cache, EffectiveFlags);
    if (FAILED (Status)) {
        goto Exit;
    }

    //
    // Mark the object as free
    //
    BIT_CLEAR (Slab->FreeMap[Bit / 8], Bit % 8);
    Slab->FreeCount++;

    //
    // Move into the appropriate list
    //
    if ((Flags & INTERNAL_SLAB_ALLOCATOR_FLAGS_DO_NOT_REMOVE_FROM_LIST) == 0) {
        if (Slab->FreeCount == Slab->Cache->ObjectCount) {
            MoveSlabToList (Slab, &Slab->Cache->Empty);
        } else {
            MoveSlabToList (Slab, &Slab->Cache->Partial);
        }
    }

Exit:
    return Status;
}
