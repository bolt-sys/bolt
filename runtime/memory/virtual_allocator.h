/**
 * @file virtual_allocator.h
 * @brief Portable Virtual Address Space (VMA) allocator.
 *
 * Tracks reserved/mapped virtual address ranges in a sorted doubly-linked list
 * of VIRTUAL_REGION descriptors allocated from a SLAB_CACHE.
 */
#pragma once

#include "runtime/memory/page_allocator.h"
#include "runtime/memory/slab_allocator.h"
#include "runtime/types.h"

EXTERN_C_START

#define VM_FLAG_NONE          0U
#define VM_FLAG_READ          BIT(0)
#define VM_FLAG_WRITE         BIT(1)
#define VM_FLAG_EXECUTE       BIT(2)
#define VM_FLAG_USER          BIT(3)
#define VM_FLAG_WRITE_THROUGH BIT(4)
#define VM_FLAG_CACHE_DISABLE BIT(5)
#define VM_FLAG_GLOBAL        BIT(6)
#define VM_FLAG_ZERO          BIT(7)

typedef enum _VM_REGION_TYPE {
    VM_REGION_RESERVED = 0, // Virtual range reserved without owned backing RAM
    VM_REGION_RAM      = 1, // Backed by physical pages owned by PageAllocator
    VM_REGION_MMIO     = 2, // Backed by physical MMIO/device memory (unmap only on free)
} VM_REGION_TYPE;

typedef struct _VIRTUAL_REGION {
    struct _VIRTUAL_REGION* Prev;
    struct _VIRTUAL_REGION* Next;
    UINTN                   Base;
    UINTN                   End;
    UINTN                   Flags;
    VM_REGION_TYPE          Type;
} VIRTUAL_REGION;

typedef struct _VIRTUAL_ALLOCATOR {
    UINTN           RangeStart;
    UINTN           RangeEnd;
    SLAB_CACHE*     NodeCache;
    VIRTUAL_REGION* Head;
    VIRTUAL_REGION* Tail;
    UINTN           RegionCount;
    UINTN           ReservedBytes;
} VIRTUAL_ALLOCATOR;

/**
 * @brief Initializes a virtual address space allocator over [RangeStart, RangeEnd).
 *
 * @param[out] Allocator     The allocator to initialize.
 * @param[in]  BaseAllocator Page allocator backing the internal VIRTUAL_REGION slab cache.
 * @param[in]  RangeStart    Inclusive start address (must be 4K-aligned).
 * @param[in]  RangeEnd      Exclusive end address (must be 4K-aligned and > RangeStart).
 *
 * @return STATUS_SUCCESS           Initialization succeeded.
 * @return STATUS_INVALID_PARAMETER Allocator/BaseAllocator is NULL or RangeStart >= RangeEnd.
 * @return STATUS_INVALID_ALIGNMENT RangeStart or RangeEnd is not 4K-aligned.
 **/
STATUS
SYSAPI
RtlVirtualAllocatorInitialize (
    OUT VIRTUAL_ALLOCATOR* Allocator,
    IN  PAGE_ALLOCATOR*    BaseAllocator,
    IN  UINTN              RangeStart,
    IN  UINTN              RangeEnd
    );

/**
 * @brief Destroys a virtual allocator and releases all internal descriptor slabs.
 *
 * @param[in,out] Allocator The allocator to destroy.
 *
 * @return STATUS_SUCCESS           Destruction succeeded.
 * @return STATUS_INVALID_PARAMETER Allocator is NULL.
 * @return STATUS_NOT_INITIALIZED   Allocator has not been initialized.
 **/
STATUS
SYSAPI
RtlVirtualAllocatorDestroy (
    IN OUT VIRTUAL_ALLOCATOR* Allocator
    );

/**
 * @brief Reserves the lowest fitting aligned virtual range in [RangeStart, RangeEnd).
 *
 * @param[in,out] Allocator   The allocator.
 * @param[in]     Size        Size in bytes (rounded up to PAGE_SIZE_4K, must be > 0).
 * @param[in]     Align       Desired alignment (0 defaults to PAGE_SIZE_4K; else power of 2 >= PAGE_SIZE_4K).
 * @param[in]     Flags       VM_FLAG_* attributes to record on the region.
 * @param[in]     Type        Backing type for the region.
 * @param[out]    BaseAddress Receives the reserved base address.
 *
 * @return STATUS_SUCCESS           Reservation succeeded.
 * @return STATUS_INVALID_PARAMETER Allocator/BaseAddress is NULL or Size is 0.
 * @return STATUS_NOT_INITIALIZED   Allocator has not been initialized.
 * @return STATUS_INVALID_ALIGNMENT Align is not 0 or a power of 2 >= PAGE_SIZE_4K.
 * @return STATUS_OUT_OF_MEMORY     No fitting gap exists or Size overflows.
 **/
STATUS
SYSAPI
RtlVirtualReserve (
    IN OUT VIRTUAL_ALLOCATOR* Allocator,
    IN     UINTN              Size,
    IN     UINTN              Align,
    IN     UINTN              Flags,
    IN     VM_REGION_TYPE     Type,
    OUT    UINTN*             BaseAddress
    );

/**
 * @brief Reserves a virtual range at a fixed 4K-aligned base address.
 *
 * @param[in,out] Allocator   The allocator.
 * @param[in]     BaseAddress Desired base address (must be 4K-aligned).
 * @param[in]     Size        Size in bytes (rounded up to PAGE_SIZE_4K, must be > 0).
 * @param[in]     Flags       VM_FLAG_* attributes to record on the region.
 * @param[in]     Type        Backing type for the region.
 *
 * @return STATUS_SUCCESS           Reservation succeeded.
 * @return STATUS_INVALID_PARAMETER Allocator is NULL or Size is 0.
 * @return STATUS_NOT_INITIALIZED   Allocator has not been initialized.
 * @return STATUS_INVALID_ALIGNMENT BaseAddress is not 4K-aligned.
 * @return STATUS_OUT_OF_RANGE      Requested range lies outside [RangeStart, RangeEnd) or overflows.
 * @return STATUS_ALREADY_EXISTS    Requested range overlaps an existing region.
 **/
STATUS
SYSAPI
RtlVirtualReserveAt (
    IN OUT VIRTUAL_ALLOCATOR* Allocator,
    IN     UINTN              BaseAddress,
    IN     UINTN              Size,
    IN     UINTN              Flags,
    IN     VM_REGION_TYPE     Type
    );

/**
 * @brief Finds the reserved region containing Address.
 *
 * @param[in]  Allocator The allocator.
 * @param[in]  Address   Virtual address to look up.
 * @param[out] RegionOut Receives a pointer to the matching VIRTUAL_REGION.
 *
 * @return STATUS_SUCCESS           Region found.
 * @return STATUS_INVALID_PARAMETER Allocator or RegionOut is NULL.
 * @return STATUS_NOT_INITIALIZED   Allocator has not been initialized.
 * @return STATUS_NOT_FOUND         No region contains Address.
 **/
STATUS
SYSAPI
RtlVirtualFindRegion (
    IN  CONST VIRTUAL_ALLOCATOR* Allocator,
    IN  UINTN                    Address,
    OUT VIRTUAL_REGION**         RegionOut
    );

/**
 * @brief Updates the recorded VM_FLAG_* flags for a region starting at BaseAddress.
 *
 * @param[in,out] Allocator   The allocator.
 * @param[in]     BaseAddress Exact base address of the region.
 * @param[in]     Size        Expected size in bytes (rounded up to PAGE_SIZE_4K), or 0 for full region.
 * @param[in]     NewFlags    New VM_FLAG_* mask.
 *
 * @return STATUS_SUCCESS           Flags updated.
 * @return STATUS_INVALID_PARAMETER Allocator is NULL or Size does not match the region size.
 * @return STATUS_NOT_INITIALIZED   Allocator has not been initialized.
 * @return STATUS_NOT_FOUND         No region starts at BaseAddress.
 **/
STATUS
SYSAPI
RtlVirtualProtect (
    IN OUT VIRTUAL_ALLOCATOR* Allocator,
    IN     UINTN              BaseAddress,
    IN     UINTN              Size,
    IN     UINTN              NewFlags
    );

/**
 * @brief Releases the region starting at BaseAddress and frees its descriptor.
 *
 * @param[in,out]    Allocator    The allocator.
 * @param[in]        BaseAddress  Exact base address of the region to release.
 * @param[out,opt]   ReleasedSize Optional output receiving the released size in bytes.
 * @param[out,opt]   ReleasedType Optional output receiving the released region type.
 *
 * @return STATUS_SUCCESS           Region released.
 * @return STATUS_INVALID_PARAMETER Allocator is NULL.
 * @return STATUS_NOT_INITIALIZED   Allocator has not been initialized.
 * @return STATUS_NOT_FOUND         No region starts at BaseAddress.
 **/
STATUS
SYSAPI
RtlVirtualRelease (
    IN OUT          VIRTUAL_ALLOCATOR* Allocator,
    IN              UINTN              BaseAddress,
    OUT OPTIONAL    UINTN*             ReleasedSize,
    OUT OPTIONAL    VM_REGION_TYPE*    ReleasedType
    );

EXTERN_C_END
