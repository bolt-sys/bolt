#include "boot/uefi/paging.h"

#include "runtime/memory/memory.h"

#define PAGE_ADDR_MASK 0x000FFFFFFFFFF000ULL

STATIC
BOOLEAN
DetectNxSupport (
    VOID
    )
{
    UINT32 MaxExtLeaf = 0;
    UINT32 Edx        = 0;

    __asm__ VOLATILE (
              "cpuid"
              : "=a" (MaxExtLeaf)
              : "a" (0x80000000U)
              : "rbx",
              "rcx",
              "rdx"
              );

    if (MaxExtLeaf < 0x80000001U) {
        return FALSE;
    }

    __asm__ VOLATILE (
              "cpuid"
              : "=d" (Edx)
              : "a" (0x80000001U)
              : "rbx",
              "rcx"
              );

    return ((Edx & (1U << 20)) != 0) ? TRUE : FALSE;
}

STATIC
EFI_STATUS
AllocTable (
    IN  EFI_BOOT_SERVICES* BootServices,
    OUT UINT64**           TableOut
    )
{
    EFI_PHYSICAL_ADDRESS Addr = 0;
    EFI_STATUS           Status;

    Status = BootServices->AllocatePages (AllocateAnyPages, EfiLoaderData, 1, &Addr);
    if (EFI_ERROR (Status)) {
        return Status;
    }

    RtlZeroMemory ((VOID*)Addr, EFI_PAGE_SIZE);
    *TableOut = (UINT64*)Addr;
    return EFI_SUCCESS;
}

STATIC
EFI_STATUS
GetOrCreateTable (
    IN  PAGE_TABLE_BUILDER* Builder,
    IN  UINT64*             Parent,
    IN  UINTN               Index,
    OUT UINT64**            ChildOut
    )
{
    UINT64     Entry = Parent[Index];
    UINT64*    Child = NULL;
    EFI_STATUS Status;

    if ((Entry & PAGE_PRESENT) != 0) {
        if ((Entry & PAGE_PS) != 0) {
            return EFI_UNSUPPORTED;
        }

        *ChildOut = (UINT64*)(Entry & PAGE_ADDR_MASK);
        return EFI_SUCCESS;
    }

    Status = AllocTable (Builder->BootServices, &Child);
    if (EFI_ERROR (Status)) {
        return Status;
    }

    Parent[Index] = ((UINT64)Child & PAGE_ADDR_MASK) | PAGE_PRESENT | PAGE_RW;
    *ChildOut     = Child;
    return EFI_SUCCESS;
}

EFI_STATUS
PagingInit (
    IN  EFI_BOOT_SERVICES*  BootServices,
    OUT PAGE_TABLE_BUILDER* Builder
    )
{
    if ((BootServices == NULL) || (Builder == NULL)) {
        return EFI_INVALID_PARAMETER;
    }

    Builder->BootServices = BootServices;
    Builder->NxSupported  = DetectNxSupport ();
    return AllocTable (BootServices, &Builder->Pml4);
}

EFI_STATUS
PagingMapRange2M (
    IN PAGE_TABLE_BUILDER* Builder,
    IN UINT64              VirtStart,
    IN UINT64              PhysStart,
    IN UINT64              Size,
    IN UINT64              Flags
    )
{
    UINT64     Start = ALIGN_DOWN (VirtStart, PAGE_SIZE_2M);
    UINT64     Phys  = ALIGN_DOWN (PhysStart, PAGE_SIZE_2M);
    UINT64     End   = ALIGN_UP (VirtStart + Size, PAGE_SIZE_2M);
    EFI_STATUS Status;

    if (!Builder->NxSupported) {
        Flags &= ~PAGE_NX;
    }

    for (UINT64 Virt = Start; Virt < End; Virt += PAGE_SIZE_2M, Phys += PAGE_SIZE_2M) {
        UINTN   Pml4Idx = (Virt >> 39) & 0x1FFULL;
        UINTN   PdptIdx = (Virt >> 30) & 0x1FFULL;
        UINTN   PdIdx   = (Virt >> 21) & 0x1FFULL;
        UINT64* Pdpt    = NULL;
        UINT64* Pd      = NULL;

        Status = GetOrCreateTable (Builder, Builder->Pml4, Pml4Idx, &Pdpt);
        if (EFI_ERROR (Status)) {
            return Status;
        }

        Status = GetOrCreateTable (Builder, Pdpt, PdptIdx, &Pd);
        if (EFI_ERROR (Status)) {
            return Status;
        }

        Pd[PdIdx] = (Phys & PAGE_ADDR_MASK) | Flags | PAGE_PRESENT | PAGE_PS;
    }

    return EFI_SUCCESS;
}

EFI_STATUS
PagingMapRange4K (
    IN PAGE_TABLE_BUILDER* Builder,
    IN UINT64              VirtStart,
    IN UINT64              PhysStart,
    IN UINT64              Size,
    IN UINT64              Flags
    )
{
    UINT64     Start = ALIGN_DOWN (VirtStart, EFI_PAGE_SIZE);
    UINT64     Phys  = ALIGN_DOWN (PhysStart, EFI_PAGE_SIZE);
    UINT64     End   = ALIGN_UP (VirtStart + Size, EFI_PAGE_SIZE);
    EFI_STATUS Status;

    if (!Builder->NxSupported) {
        Flags &= ~PAGE_NX;
    }

    for (UINT64 Virt = Start; Virt < End; Virt += EFI_PAGE_SIZE, Phys += EFI_PAGE_SIZE) {
        UINTN   Pml4Idx = (Virt >> 39) & 0x1FFULL;
        UINTN   PdptIdx = (Virt >> 30) & 0x1FFULL;
        UINTN   PdIdx   = (Virt >> 21) & 0x1FFULL;
        UINTN   PtIdx   = (Virt >> 12) & 0x1FFULL;
        UINT64* Pdpt    = NULL;
        UINT64* Pd      = NULL;
        UINT64* Pt      = NULL;

        Status = GetOrCreateTable (Builder, Builder->Pml4, Pml4Idx, &Pdpt);
        if (EFI_ERROR (Status)) {
            return Status;
        }

        Status = GetOrCreateTable (Builder, Pdpt, PdptIdx, &Pd);
        if (EFI_ERROR (Status)) {
            return Status;
        }

        Status = GetOrCreateTable (Builder, Pd, PdIdx, &Pt);
        if (EFI_ERROR (Status)) {
            return Status;
        }

        Pt[PtIdx] = (Phys & PAGE_ADDR_MASK) | Flags | PAGE_PRESENT;
    }

    return EFI_SUCCESS;
}

EFI_STATUS
PagingMapKernel (
    IN PAGE_TABLE_BUILDER*  Builder,
    IN CONST LOADED_KERNEL* Kernel
    )
{
    EFI_STATUS Status;

    for (UINT32 i = 0; i < Kernel->SegmentCount; i++) {
        CONST LOADED_SEGMENT* Seg       = &Kernel->Segments[i];
        UINT64                SegStart  = ALIGN_DOWN (Seg->VirtualAddress, EFI_PAGE_SIZE);
        UINT64                SegEnd    = ALIGN_UP (Seg->VirtualAddress + Seg->MemorySize, EFI_PAGE_SIZE);
        UINT64                Offset    = Seg->VirtualAddress - SegStart;
        UINT64                PhysStart = Seg->PhysicalAddress - Offset;
        UINT64                Flags     = PAGE_PRESENT;

        if ((Seg->Flags & ELF_PF_W) != 0) {
            Flags |= PAGE_RW;
        }

        if (((Seg->Flags & ELF_PF_X) == 0) && Builder->NxSupported) {
            Flags |= PAGE_NX;
        }

        Status = PagingMapRange4K (Builder, SegStart, PhysStart, SegEnd - SegStart, Flags);
        if (EFI_ERROR (Status)) {
            return Status;
        }
    }

    return EFI_SUCCESS;
}
