#include "kernel/memory/vmm.h"

#include "runtime/memory/memory.h"
#include "runtime/memory/virtual_allocator.h"

STATIC PAGING_CONTEXT    g_KernelPaging;
STATIC VIRTUAL_ALLOCATOR g_KernelVirtualAllocator;
STATIC PAGE_ALLOCATOR*   g_VmmPageAllocator;
STATIC UINT64            g_VmmHhdmOffset;
STATIC BOOLEAN           g_VmmInitialized;

STATUS
SYSAPI
VmmInit (
    IN CONST BOLT_BOOT_INFO* BootInfo,
    IN PAGE_ALLOCATOR*       PageAllocator
    )
{
    STATUS Status;

    Status = STATUS_SUCCESS;

    if ((BootInfo == NULL) || (PageAllocator == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    Status = PagingInitCurrent (&g_KernelPaging, BootInfo->HhdmOffset, PageAllocator);
    if (FAILED (Status)) {
        goto Exit;
    }

    Status = PagingClearLowerHalf (&g_KernelPaging);
    if (FAILED (Status)) {
        goto Exit;
    }

    Status = RtlVirtualAllocatorInitialize (
               &g_KernelVirtualAllocator,
               PageAllocator,
               KERNEL_VMM_START,
               KERNEL_VMM_END
               );
    if (FAILED (Status)) {
        goto Exit;
    }

    g_VmmPageAllocator = PageAllocator;
    g_VmmHhdmOffset    = BootInfo->HhdmOffset;
    g_VmmInitialized   = TRUE;

Exit:
    return Status;
}

STATUS
SYSAPI
AllocateVirtualMemory (
    IN  UINTN  Size,
    IN  UINTN  Flags,
    OUT VOID** Address
    )
{
    STATUS Status;
    UINTN  AlignedSize;
    UINTN  VirtBase;
    UINTN  Mapped;

    Status   = STATUS_SUCCESS;
    VirtBase = 0;
    Mapped   = 0;

    if ((Address == NULL) || (Size == 0)) {
        if (Address != NULL) {
            *Address = NULL;
        }

        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    *Address = NULL;

    if (!g_VmmInitialized) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    if (Size > (UINTN_MAX - (PAGE_SIZE_4K - 1))) {
        Status = STATUS_OUT_OF_MEMORY;
        goto Exit;
    }

    AlignedSize = ALIGN_UP (Size, PAGE_SIZE_4K);

    Status = RtlVirtualReserve (
               &g_KernelVirtualAllocator,
               AlignedSize,
               PAGE_SIZE_4K,
               Flags,
               VM_REGION_RAM,
               &VirtBase
               );
    if (FAILED (Status)) {
        goto Exit;
    }

    for (UINTN Offset = 0; Offset < AlignedSize; Offset += PAGE_SIZE_4K) {
        VOID* PageVirt = NULL;
        UINTN PagePhys;

        Status = PA_ALLOCATE (g_VmmPageAllocator, &PageVirt, 1, PAGE_SIZE_4K);
        if (FAILED (Status)) {
            goto Rollback;
        }

        if ((Flags & VM_FLAG_ZERO) != 0) {
            RtlZeroMemory (PageVirt, PAGE_SIZE_4K);
        }

        PagePhys = (UINTN)PageVirt - g_VmmHhdmOffset;

        Status = PagingMapPage (&g_KernelPaging, VirtBase + Offset, PagePhys, Flags);
        if (FAILED (Status)) {
            PA_FREE (g_VmmPageAllocator, &PageVirt, 1, PAGE_SIZE_4K);
            goto Rollback;
        }

        Mapped += PAGE_SIZE_4K;
    }

    *Address = (VOID*)VirtBase;
    goto Exit;

Rollback:
    for (UINTN Offset = 0; Offset < Mapped; Offset += PAGE_SIZE_4K) {
        UINTN PagePhys = 0;

        if (SUCCEEDED (PagingUnmapPage (&g_KernelPaging, VirtBase + Offset, &PagePhys))) {
            VOID* PageVirt = (VOID*)(g_VmmHhdmOffset + PagePhys);

            PA_FREE (g_VmmPageAllocator, &PageVirt, 1, PAGE_SIZE_4K);
        }
    }

    RtlVirtualRelease (&g_KernelVirtualAllocator, VirtBase, NULL, NULL);
    *Address = NULL;

Exit:
    return Status;
}

STATUS
SYSAPI
FreeVirtualMemory (
    IN OUT VOID** Address
    )
{
    STATUS          Status;
    UINTN           VirtBase;
    VIRTUAL_REGION* Region;
    UINTN           RegionSize;

    Status = STATUS_SUCCESS;

    if ((Address == NULL) || (*Address == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!g_VmmInitialized) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    VirtBase = (UINTN)(*Address);

    Status = RtlVirtualFindRegion (&g_KernelVirtualAllocator, VirtBase, &Region);
    if (FAILED (Status)) {
        goto Exit;
    }

    if (Region->Base != VirtBase) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    if (Region->Type != VM_REGION_RAM) {
        Status = STATUS_INVALID_OPERATION;
        goto Exit;
    }

    RegionSize = Region->End - Region->Base;

    for (UINTN Offset = 0; Offset < RegionSize; Offset += PAGE_SIZE_4K) {
        UINTN PagePhys = 0;

        if (SUCCEEDED (PagingUnmapPage (&g_KernelPaging, VirtBase + Offset, &PagePhys))) {
            VOID* PageVirt = (VOID*)(g_VmmHhdmOffset + PagePhys);

            PA_FREE (g_VmmPageAllocator, &PageVirt, 1, PAGE_SIZE_4K);
        }
    }

    Status = RtlVirtualRelease (&g_KernelVirtualAllocator, VirtBase, NULL, NULL);
    if (FAILED (Status)) {
        goto Exit;
    }

    *Address = NULL;

Exit:
    return Status;
}

STATUS
SYSAPI
ProtectVirtualMemory (
    IN VOID* Address,
    IN UINTN Size,
    IN UINTN Flags
    )
{
    STATUS          Status;
    UINTN           VirtBase;
    VIRTUAL_REGION* Region;
    UINTN           OldFlags;
    UINTN           ProtectSize;

    Status = STATUS_SUCCESS;

    if (Address == NULL) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!g_VmmInitialized) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    VirtBase = (UINTN)Address;

    Status = RtlVirtualFindRegion (&g_KernelVirtualAllocator, VirtBase, &Region);
    if (FAILED (Status)) {
        goto Exit;
    }

    if (Region->Base != VirtBase) {
        Status = STATUS_NOT_FOUND;
        goto Exit;
    }

    OldFlags    = Region->Flags;
    ProtectSize = (Size == 0) ? (Region->End - Region->Base) : Size;

    Status = RtlVirtualProtect (&g_KernelVirtualAllocator, VirtBase, Size, Flags);
    if (FAILED (Status)) {
        goto Exit;
    }

    Status = PagingProtectRange (&g_KernelPaging, VirtBase, ProtectSize, Flags);
    if (FAILED (Status)) {
        RtlVirtualProtect (&g_KernelVirtualAllocator, VirtBase, Size, OldFlags);
        goto Exit;
    }

Exit:
    return Status;
}

STATUS
SYSAPI
MapPhysicalMemory (
    IN  UINTN  PhysicalAddress,
    IN  UINTN  Size,
    IN  UINTN  Flags,
    OUT VOID** VirtualAddress
    )
{
    STATUS Status;
    UINTN  Offset;
    UINTN  PhysBase;
    UINTN  AlignedSize;
    UINTN  VirtBase;

    Status   = STATUS_SUCCESS;
    VirtBase = 0;

    if ((VirtualAddress == NULL) || (Size == 0)) {
        if (VirtualAddress != NULL) {
            *VirtualAddress = NULL;
        }

        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    *VirtualAddress = NULL;

    if (!g_VmmInitialized) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    Offset   = PhysicalAddress & (PAGE_SIZE_4K - 1);
    PhysBase = ALIGN_DOWN (PhysicalAddress, PAGE_SIZE_4K);

    if ((Size > (UINTN_MAX - Offset)) || ((Offset + Size) > (UINTN_MAX - (PAGE_SIZE_4K - 1)))) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    AlignedSize = ALIGN_UP (Offset + Size, PAGE_SIZE_4K);

    if (AlignedSize > (UINTN_MAX - PhysBase)) {
        Status = STATUS_OUT_OF_RANGE;
        goto Exit;
    }

    Status = RtlVirtualReserve (
               &g_KernelVirtualAllocator,
               AlignedSize,
               PAGE_SIZE_4K,
               Flags,
               VM_REGION_MMIO,
               &VirtBase
               );
    if (FAILED (Status)) {
        goto Exit;
    }

    Status = PagingMapRange (&g_KernelPaging, VirtBase, PhysBase, AlignedSize, Flags);
    if (FAILED (Status)) {
        RtlVirtualRelease (&g_KernelVirtualAllocator, VirtBase, NULL, NULL);
        goto Exit;
    }

    *VirtualAddress = (VOID*)(VirtBase + Offset);

Exit:
    return Status;
}

STATUS
SYSAPI
UnmapPhysicalMemory (
    IN OUT VOID** VirtualAddress
    )
{
    STATUS          Status;
    UINTN           VirtBase;
    VIRTUAL_REGION* Region;
    UINTN           RegionSize;

    Status = STATUS_SUCCESS;

    if ((VirtualAddress == NULL) || (*VirtualAddress == NULL)) {
        Status = STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    if (!g_VmmInitialized) {
        Status = STATUS_NOT_INITIALIZED;
        goto Exit;
    }

    VirtBase = ALIGN_DOWN ((UINTN)(*VirtualAddress), PAGE_SIZE_4K);

    Status = RtlVirtualFindRegion (&g_KernelVirtualAllocator, VirtBase, &Region);
    if (FAILED (Status)) {
        goto Exit;
    }

    if (Region->Base != VirtBase) {
        Status = STATUS_INVALID_ADDRESS;
        goto Exit;
    }

    if (Region->Type != VM_REGION_MMIO) {
        Status = STATUS_INVALID_OPERATION;
        goto Exit;
    }

    RegionSize = Region->End - Region->Base;

    Status = PagingUnmapRange (&g_KernelPaging, VirtBase, RegionSize);
    if (FAILED (Status)) {
        goto Exit;
    }

    Status = RtlVirtualRelease (&g_KernelVirtualAllocator, VirtBase, NULL, NULL);
    if (FAILED (Status)) {
        goto Exit;
    }

    *VirtualAddress = NULL;

Exit:
    return Status;
}

STATUS
SYSAPI
TranslateVirtualAddress (
    IN  CONST VOID* VirtualAddress,
    OUT UINTN*      PhysicalAddress
    )
{
    if (!g_VmmInitialized) {
        if (PhysicalAddress != NULL) {
            *PhysicalAddress = 0;
        }

        return STATUS_NOT_INITIALIZED;
    }

    return PagingTranslate (&g_KernelPaging, (UINTN)VirtualAddress, PhysicalAddress, NULL);
}

PAGING_CONTEXT*
SYSAPI
VmmGetKernelPaging (
    VOID
    )
{
    if (!g_VmmInitialized) {
        return NULL;
    }

    return &g_KernelPaging;
}
