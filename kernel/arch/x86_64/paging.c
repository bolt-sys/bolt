#include "kernel/arch/x86_64/paging.h"

#include "runtime/memory/memory.h"
#include "runtime/memory/virtual_allocator.h"

#define IA32_EFER_MSR 0xC0000080U
#define EFER_NXE      BIT(11)

// --------------------------------------------------------- Hardware Helpers

STATIC
INLINE
UINT64
ReadCr3 (
    VOID
    )
{
    UINT64 Value;

    __asm__ VOLATILE ("mov %%cr3, %0" : "=r" (Value));
    return Value;
}

STATIC
INLINE
VOID
WriteCr3 (
    IN UINT64 Value
    )
{
    __asm__ VOLATILE ("mov %0, %%cr3" : : "r" (Value) : "memory");
}

STATIC
INLINE
UINT64
ReadMsr (
    IN UINT32 Msr
    )
{
    UINT32 Low;
    UINT32 High;

    __asm__ VOLATILE (
              "rdmsr"
              : "=a" (Low),
              "=d" (High)
              : "c" (Msr)
              );
    return ((UINT64)High << 32) | (UINT64)Low;
}

STATIC
INLINE
VOID
Invlpg (
    IN UINTN VirtualAddress
    )
{
    __asm__ VOLATILE ("invlpg (%0)" : : "r" (VirtualAddress) : "memory");
}

STATIC
INLINE
BOOLEAN
PagingIsCanonical (
    IN UINT64 Address
    )
{
    UINT64 Top = Address >> 47;

    return ((Top == 0) || (Top == 0x1FFFFULL)) ? TRUE : FALSE;
}

STATIC
INLINE
BOOLEAN
PagingIsActive (
    IN CONST PAGING_CONTEXT* Context
    )
{
    return (Context->Pml4Physical == (ReadCr3 () & X86_PTE_ADDR_MASK)) ? TRUE : FALSE;
}

// ------------------------------------------------------------ Flag Helpers

STATIC
UINT64
PagingVmFlagsToPte (
    IN CONST PAGING_CONTEXT* Context,
    IN UINTN                 Flags
    )
{
    UINT64 Pte = X86_PTE_PRESENT;

    if ((Flags & VM_FLAG_WRITE) != 0) {
        Pte |= X86_PTE_RW;
    }

    if ((Flags & VM_FLAG_USER) != 0) {
        Pte |= X86_PTE_USER;
    }

    if ((Flags & VM_FLAG_WRITE_THROUGH) != 0) {
        Pte |= X86_PTE_PWT;
    }

    if ((Flags & VM_FLAG_CACHE_DISABLE) != 0) {
        Pte |= X86_PTE_PCD;
    }

    if ((Flags & VM_FLAG_GLOBAL) != 0) {
        Pte |= X86_PTE_GLOBAL;
    }

    if (Context->NxSupported && ((Flags & VM_FLAG_EXECUTE) == 0)) {
        Pte |= X86_PTE_NX;
    }

    return Pte;
}

STATIC
UINTN
PagingPteToVmFlags (
    IN CONST PAGING_CONTEXT* Context,
    IN UINT64                Pte
    )
{
    UINTN Flags = VM_FLAG_READ;

    if ((Pte & X86_PTE_RW) != 0) {
        Flags |= VM_FLAG_WRITE;
    }

    if ((Pte & X86_PTE_USER) != 0) {
        Flags |= VM_FLAG_USER;
    }

    if ((Pte & X86_PTE_PWT) != 0) {
        Flags |= VM_FLAG_WRITE_THROUGH;
    }

    if ((Pte & X86_PTE_PCD) != 0) {
        Flags |= VM_FLAG_CACHE_DISABLE;
    }

    if ((Pte & X86_PTE_GLOBAL) != 0) {
        Flags |= VM_FLAG_GLOBAL;
    }

    if (!Context->NxSupported || ((Pte & X86_PTE_NX) == 0)) {
        Flags |= VM_FLAG_EXECUTE;
    }

    return Flags;
}

// ------------------------------------------------------ Table Walk Helpers

STATIC
STATUS
PagingGetOrCreateChild (
    IN OUT PAGING_CONTEXT* Context,
    IN OUT UINT64*         Parent,
    IN     UINTN           Index,
    IN     BOOLEAN         User,
    OUT    UINT64**        ChildOut
    )
{
    UINT64 Entry = Parent[Index];
    VOID*  NewTableVirt;
    UINT64 NewTablePhys;
    UINT64 Flags;
    STATUS Status;

    if ((Entry & X86_PTE_PRESENT) != 0) {
        if ((Entry & X86_PTE_PS) != 0) {
            return STATUS_INVALID_STATE;
        }

        if (User && ((Entry & X86_PTE_USER) == 0)) {
            Parent[Index] = Entry | X86_PTE_USER;
        }

        *ChildOut = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));
        return STATUS_SUCCESS;
    }

    NewTableVirt = NULL;
    Status       = PA_ALLOCATE (Context->PageAllocator, &NewTableVirt, 1, PAGE_SIZE_4K);
    if (FAILED (Status)) {
        return Status;
    }

    RtlZeroMemory (NewTableVirt, PAGE_SIZE_4K);

    NewTablePhys = (UINT64)NewTableVirt - Context->HhdmOffset;
    Flags        = X86_PTE_PRESENT | X86_PTE_RW | (User ? X86_PTE_USER : 0);

    Parent[Index] = (NewTablePhys & X86_PTE_ADDR_MASK) | Flags;
    *ChildOut     = (UINT64*)NewTableVirt;
    return STATUS_SUCCESS;
}

STATIC
STATUS
PagingWalkToPtEntry (
    IN  CONST PAGING_CONTEXT* Context,
    IN  UINTN                 VirtualAddress,
    OUT UINT64**              PtEntryOut
    )
{
    UINTN   Pml4Idx = (VirtualAddress >> 39) & 0x1FFULL;
    UINTN   PdptIdx = (VirtualAddress >> 30) & 0x1FFULL;
    UINTN   PdIdx   = (VirtualAddress >> 21) & 0x1FFULL;
    UINTN   PtIdx   = (VirtualAddress >> 12) & 0x1FFULL;
    UINT64  Entry;
    UINT64* Table;

    Entry = Context->Pml4Virtual[Pml4Idx];
    if ((Entry & X86_PTE_PRESENT) == 0) {
        return STATUS_NOT_FOUND;
    }

    Table = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));
    Entry = Table[PdptIdx];
    if ((Entry & X86_PTE_PRESENT) == 0) {
        return STATUS_NOT_FOUND;
    }

    if ((Entry & X86_PTE_PS) != 0) {
        return STATUS_INVALID_STATE;
    }

    Table = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));
    Entry = Table[PdIdx];
    if ((Entry & X86_PTE_PRESENT) == 0) {
        return STATUS_NOT_FOUND;
    }

    if ((Entry & X86_PTE_PS) != 0) {
        return STATUS_INVALID_STATE;
    }

    Table = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));
    if ((Table[PtIdx] & X86_PTE_PRESENT) == 0) {
        return STATUS_NOT_FOUND;
    }

    *PtEntryOut = &Table[PtIdx];
    return STATUS_SUCCESS;
}

STATIC
VOID
PagingFreeTableRecursive (
    IN PAGING_CONTEXT* Context,
    IN UINT64*         Table,
    IN UINTN           Level
    )
{
    if (Level > 1) {
        for (UINTN i = 0; i < 512; i++) {
            UINT64 Entry = Table[i];

            if (((Entry & X86_PTE_PRESENT) != 0) && ((Entry & X86_PTE_PS) == 0)) {
                UINT64* Child = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));

                PagingFreeTableRecursive (Context, Child, Level - 1);
                Table[i] = 0;
            }
        }
    }

    VOID* PagePtr = (VOID*)Table;

    PA_FREE (Context->PageAllocator, &PagePtr, 1, PAGE_SIZE_4K);
}

// ---------------------------------------------------------------- Public API

STATUS
SYSAPI
PagingInitCurrent (
    OUT PAGING_CONTEXT* Context,
    IN  UINT64          HhdmOffset,
    IN  PAGE_ALLOCATOR* PageAllocator
    )
{
    STATUS Status;
    UINT64 Cr3Phys;

    Status = STATUS_SUCCESS;

    if ((Context == NULL) || (PageAllocator == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    Cr3Phys = ReadCr3 () & X86_PTE_ADDR_MASK;

    Context->Pml4Physical  = Cr3Phys;
    Context->Pml4Virtual   = (UINT64*)(HhdmOffset + Cr3Phys);
    Context->HhdmOffset    = HhdmOffset;
    Context->PageAllocator = PageAllocator;
    Context->NxSupported   = ((ReadMsr (IA32_EFER_MSR) & EFER_NXE) != 0) ? TRUE : FALSE;

Exit:
    return Status;
}

STATUS
SYSAPI
PagingClearLowerHalf (
    IN OUT PAGING_CONTEXT* Context
    )
{
    STATUS Status;

    Status = STATUS_SUCCESS;

    if ((Context == NULL) || (Context->Pml4Virtual == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    // Drop bootloader identity mappings without freeing bootloader-owned table pages.
    for (UINTN i = 0; i < 256; i++) {
        Context->Pml4Virtual[i] = 0;
    }

    if (PagingIsActive (Context)) {
        PagingFlushAll ();
    }

Exit:
    return Status;
}

STATUS
SYSAPI
PagingCreateAddressSpace (
    OUT PAGING_CONTEXT*       NewContext,
    IN  CONST PAGING_CONTEXT* KernelContext
    )
{
    STATUS  Status;
    VOID*   Pml4Virt;
    UINT64* Pml4;

    Status   = STATUS_SUCCESS;
    Pml4Virt = NULL;

    if ((NewContext == NULL) || (KernelContext == NULL) || (KernelContext->PageAllocator == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    Status = PA_ALLOCATE (KernelContext->PageAllocator, &Pml4Virt, 1, PAGE_SIZE_4K);
    if (FAILED (Status)) {
        goto Exit;
    }

    Pml4 = (UINT64*)Pml4Virt;
    RtlZeroMemory (Pml4, PAGE_SIZE_4K);

    // Share higher-half kernel mappings (PML4 entries 256..511).
    for (UINTN i = 256; i < 512; i++) {
        Pml4[i] = KernelContext->Pml4Virtual[i];
    }

    NewContext->Pml4Physical  = (UINT64)Pml4Virt - KernelContext->HhdmOffset;
    NewContext->Pml4Virtual   = Pml4;
    NewContext->HhdmOffset    = KernelContext->HhdmOffset;
    NewContext->PageAllocator = KernelContext->PageAllocator;
    NewContext->NxSupported   = KernelContext->NxSupported;

Exit:
    return Status;
}

STATUS
SYSAPI
PagingDestroyAddressSpace (
    IN OUT PAGING_CONTEXT* Context
    )
{
    STATUS Status;
    VOID*  Pml4Ptr;

    Status = STATUS_SUCCESS;

    if ((Context == NULL) || (Context->Pml4Virtual == NULL) || (Context->PageAllocator == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (PagingIsActive (Context)) {
        Status = STATUS_INVALID_STATE;
        goto Exit;
    }

    // Only free lower-half user-space page tables; upper half is shared kernel space.
    for (UINTN i = 0; i < 256; i++) {
        UINT64 Entry = Context->Pml4Virtual[i];

        if (((Entry & X86_PTE_PRESENT) != 0) && ((Entry & X86_PTE_PS) == 0)) {
            UINT64* Pdpt = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));

            PagingFreeTableRecursive (Context, Pdpt, 3);
            Context->Pml4Virtual[i] = 0;
        }
    }

    Pml4Ptr = (VOID*)Context->Pml4Virtual;
    Status  = PA_FREE (Context->PageAllocator, &Pml4Ptr, 1, PAGE_SIZE_4K);
    if (FAILED (Status)) {
        goto Exit;
    }

    RtlZeroMemory (Context, sizeof (*Context));

Exit:
    return Status;
}

VOID
SYSAPI
PagingActivate (
    IN CONST PAGING_CONTEXT* Context
    )
{
    if (Context != NULL) {
        WriteCr3 (Context->Pml4Physical);
    }
}

VOID
SYSAPI
PagingFlushPage (
    IN UINTN VirtualAddress
    )
{
    Invlpg (VirtualAddress);
}

VOID
SYSAPI
PagingFlushAll (
    VOID
    )
{
    WriteCr3 (ReadCr3 ());
}

STATUS
SYSAPI
PagingMapPage (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           PhysicalAddress,
    IN     UINTN           Flags
    )
{
    STATUS  Status;
    UINTN   Pml4Idx;
    UINTN   PdptIdx;
    UINTN   PdIdx;
    UINTN   PtIdx;
    BOOLEAN User;
    UINT64* Pdpt;
    UINT64* Pd;
    UINT64* Pt;

    Status = STATUS_SUCCESS;

    if ((Context == NULL) || (Context->Pml4Virtual == NULL) || (Context->PageAllocator == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!IS_ALIGNED (VirtualAddress, PAGE_SIZE_4K) || !IS_ALIGNED (PhysicalAddress, PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (!PagingIsCanonical (VirtualAddress)) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    Pml4Idx = (VirtualAddress >> 39) & 0x1FFULL;
    PdptIdx = (VirtualAddress >> 30) & 0x1FFULL;
    PdIdx   = (VirtualAddress >> 21) & 0x1FFULL;
    PtIdx   = (VirtualAddress >> 12) & 0x1FFULL;
    User    = ((Flags & VM_FLAG_USER) != 0) ? TRUE : FALSE;

    Status = PagingGetOrCreateChild (Context, Context->Pml4Virtual, Pml4Idx, User, &Pdpt);
    if (FAILED (Status)) {
        goto Exit;
    }

    Status = PagingGetOrCreateChild (Context, Pdpt, PdptIdx, User, &Pd);
    if (FAILED (Status)) {
        goto Exit;
    }

    Status = PagingGetOrCreateChild (Context, Pd, PdIdx, User, &Pt);
    if (FAILED (Status)) {
        goto Exit;
    }

    if ((Pt[PtIdx] & X86_PTE_PRESENT) != 0) {
        Status = STATUS_ALREADY_EXISTS;
        goto Exit;
    }

    Pt[PtIdx] = ((UINT64)PhysicalAddress & X86_PTE_ADDR_MASK) | PagingVmFlagsToPte (Context, Flags);

    if (PagingIsActive (Context)) {
        PagingFlushPage (VirtualAddress);
    }

Exit:
    return Status;
}

STATUS
SYSAPI
PagingMapRange (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           PhysicalAddress,
    IN     UINTN           Size,
    IN     UINTN           Flags
    )
{
    STATUS Status;
    UINTN  AlignedSize;
    UINTN  Mapped;

    Status = STATUS_SUCCESS;
    Mapped = 0;

    if ((Context == NULL) || (Size == 0)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!IS_ALIGNED (VirtualAddress, PAGE_SIZE_4K) || !IS_ALIGNED (PhysicalAddress, PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (Size > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    AlignedSize = ALIGN_UP (Size, PAGE_SIZE_4K);

    if ((AlignedSize > (UINTN_MAX - VirtualAddress)) || (AlignedSize > (UINTN_MAX - PhysicalAddress))) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    for (UINTN Offset = 0; Offset < AlignedSize; Offset += PAGE_SIZE_4K) {
        Status = PagingMapPage (Context, VirtualAddress + Offset, PhysicalAddress + Offset, Flags);
        if (FAILED (Status)) {
            // Roll back all pages mapped so far.
            for (UINTN Rollback = 0; Rollback < Mapped; Rollback += PAGE_SIZE_4K) {
                PagingUnmapPage (Context, VirtualAddress + Rollback, NULL);
            }

            goto Exit;
        }

        Mapped += PAGE_SIZE_4K;
    }

Exit:
    return Status;
}

STATUS
SYSAPI
PagingUnmapPage (
    IN OUT       PAGING_CONTEXT* Context,
    IN           UINTN           VirtualAddress,
    OUT OPTIONAL UINTN*          OutPhysicalAddress
    )
{
    STATUS  Status;
    UINT64* PtEntry;

    Status = STATUS_SUCCESS;

    if (OutPhysicalAddress != NULL) {
        *OutPhysicalAddress = 0;
    }

    if ((Context == NULL) || (Context->Pml4Virtual == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!IS_ALIGNED (VirtualAddress, PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (!PagingIsCanonical (VirtualAddress)) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    Status = PagingWalkToPtEntry (Context, VirtualAddress, &PtEntry);
    if (FAILED (Status)) {
        goto Exit;
    }

    if (OutPhysicalAddress != NULL) {
        *OutPhysicalAddress = (UINTN)(*PtEntry & X86_PTE_ADDR_MASK);
    }

    *PtEntry = 0;

    if (PagingIsActive (Context)) {
        PagingFlushPage (VirtualAddress);
    }

Exit:
    return Status;
}

STATUS
SYSAPI
PagingUnmapRange (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           Size
    )
{
    STATUS Status;
    UINTN  AlignedSize;

    Status = STATUS_SUCCESS;

    if ((Context == NULL) || (Size == 0)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!IS_ALIGNED (VirtualAddress, PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (Size > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    AlignedSize = ALIGN_UP (Size, PAGE_SIZE_4K);

    if (AlignedSize > (UINTN_MAX - VirtualAddress)) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    for (UINTN Offset = 0; Offset < AlignedSize; Offset += PAGE_SIZE_4K) {
        STATUS UnmapStatus = PagingUnmapPage (Context, VirtualAddress + Offset, NULL);

        if (FAILED (UnmapStatus) && (UnmapStatus != STATUS_NOT_FOUND)) {
            Status = UnmapStatus;
            goto Exit;
        }
    }

Exit:
    return Status;
}

STATUS
SYSAPI
PagingProtectPage (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           Flags
    )
{
    STATUS  Status;
    UINT64* PtEntry;
    UINT64  PhysAddr;

    Status = STATUS_SUCCESS;

    if ((Context == NULL) || (Context->Pml4Virtual == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!IS_ALIGNED (VirtualAddress, PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (!PagingIsCanonical (VirtualAddress)) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    Status = PagingWalkToPtEntry (Context, VirtualAddress, &PtEntry);
    if (FAILED (Status)) {
        goto Exit;
    }

    PhysAddr = *PtEntry & X86_PTE_ADDR_MASK;
    *PtEntry = PhysAddr | PagingVmFlagsToPte (Context, Flags);

    if (PagingIsActive (Context)) {
        PagingFlushPage (VirtualAddress);
    }

Exit:
    return Status;
}

STATUS
SYSAPI
PagingProtectRange (
    IN OUT PAGING_CONTEXT* Context,
    IN     UINTN           VirtualAddress,
    IN     UINTN           Size,
    IN     UINTN           Flags
    )
{
    STATUS Status;
    UINTN  AlignedSize;

    Status = STATUS_SUCCESS;

    if ((Context == NULL) || (Size == 0)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!IS_ALIGNED (VirtualAddress, PAGE_SIZE_4K)) {
        Status = STATUS_INVALID_ALIGNMENT;
        goto Exit;
    }

    if (Size > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    AlignedSize = ALIGN_UP (Size, PAGE_SIZE_4K);

    if (AlignedSize > (UINTN_MAX - VirtualAddress)) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    for (UINTN Offset = 0; Offset < AlignedSize; Offset += PAGE_SIZE_4K) {
        Status = PagingProtectPage (Context, VirtualAddress + Offset, Flags);
        if (FAILED (Status)) {
            goto Exit;
        }
    }

Exit:
    return Status;
}

STATUS
SYSAPI
PagingTranslate (
    IN  CONST PAGING_CONTEXT* Context,
    IN  UINTN                 VirtualAddress,
    OUT UINTN*                PhysicalAddress,
    OUT OPTIONAL UINTN*       Flags
    )
{
    STATUS  Status;
    UINTN   Pml4Idx;
    UINTN   PdptIdx;
    UINTN   PdIdx;
    UINTN   PtIdx;
    UINT64  Entry;
    UINT64* Table;

    Status = STATUS_SUCCESS;

    if ((Context == NULL) || (Context->Pml4Virtual == NULL) || (PhysicalAddress == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    *PhysicalAddress = 0;

    if (Flags != NULL) {
        *Flags = 0;
    }

    if (!PagingIsCanonical (VirtualAddress)) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    Pml4Idx = (VirtualAddress >> 39) & 0x1FFULL;
    PdptIdx = (VirtualAddress >> 30) & 0x1FFULL;
    PdIdx   = (VirtualAddress >> 21) & 0x1FFULL;
    PtIdx   = (VirtualAddress >> 12) & 0x1FFULL;

    Entry = Context->Pml4Virtual[Pml4Idx];
    if ((Entry & X86_PTE_PRESENT) == 0) {
        Status = STATUS_NOT_FOUND;
        goto Exit;
    }

    Table = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));
    Entry = Table[PdptIdx];
    if ((Entry & X86_PTE_PRESENT) == 0) {
        Status = STATUS_NOT_FOUND;
        goto Exit;
    }

    // 1 GiB huge page.
    if ((Entry & X86_PTE_PS) != 0) {
        *PhysicalAddress = (UINTN)((Entry & 0x000FFFFFC0000000ULL) | (VirtualAddress & 0x3FFFFFFFULL));
        if (Flags != NULL) {
            *Flags = PagingPteToVmFlags (Context, Entry);
        }

        goto Exit;
    }

    Table = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));
    Entry = Table[PdIdx];
    if ((Entry & X86_PTE_PRESENT) == 0) {
        Status = STATUS_NOT_FOUND;
        goto Exit;
    }

    // 2 MiB huge page.
    if ((Entry & X86_PTE_PS) != 0) {
        *PhysicalAddress = (UINTN)((Entry & 0x000FFFFFFFE00000ULL) | (VirtualAddress & 0x1FFFFFULL));
        if (Flags != NULL) {
            *Flags = PagingPteToVmFlags (Context, Entry);
        }

        goto Exit;
    }

    Table = (UINT64*)(Context->HhdmOffset + (Entry & X86_PTE_ADDR_MASK));
    Entry = Table[PtIdx];
    if ((Entry & X86_PTE_PRESENT) == 0) {
        Status = STATUS_NOT_FOUND;
        goto Exit;
    }

    *PhysicalAddress = (UINTN)((Entry & X86_PTE_ADDR_MASK) | (VirtualAddress & 0xFFFULL));
    if (Flags != NULL) {
        *Flags = PagingPteToVmFlags (Context, Entry);
    }

Exit:
    return Status;
}
