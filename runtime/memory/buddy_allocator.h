/**
 * @file buddy_allocator.h
 * @brief Freestanding multi-region intrusive buddy page allocator.
 */
#pragma once

#include "runtime/memory/page_allocator.h"
#include "runtime/status.h"
#include "runtime/types.h"

EXTERN_C_START

#define BUDDY_MAX_ORDER       18U // Order 0 = 4 KiB, Order 9 = 2 MiB, Order 18 = 1 GiB
#define BUDDY_ORDER_COUNT     (BUDDY_MAX_ORDER + 1U)
#define BUDDY_MAXIMUM_REGIONS 128U

typedef struct _BUDDY_NODE {
    struct _BUDDY_NODE* Prev;
    struct _BUDDY_NODE* Next;
} BUDDY_NODE;

STATIC_ASSERT (sizeof (BUDDY_NODE) <= PAGE_SIZE_4K, "BUDDY_NODE exceeds PAGE_SIZE_4K");

typedef struct _BUDDY_REGION {
    UINTN  RawStart;
    UINTN  RawEnd;
    UINTN  UsableStart;
    UINTN  UsableEnd;
    UINT8* Bitmap;
    UINTN  TotalBits;
    UINTN  OrderBitOffsets[BUDDY_ORDER_COUNT];
} BUDDY_REGION;

typedef struct _BUDDY_ALLOCATOR {
    // Inherited from PAGE_ALLOCATOR
    PA_ALLOCATE_PAGES AllocatePages;
    PA_FREE_PAGES     FreePages;

    // Buddy allocator specific
    BUDDY_NODE*       FreeLists[BUDDY_ORDER_COUNT];
    BUDDY_REGION      Regions[BUDDY_MAXIMUM_REGIONS];
    UINTN             RegionCount;
    UINTN             TotalPages;
    UINTN             FreePageCount;
} BUDDY_ALLOCATOR;

/**
 * @brief Initializes a buddy page allocator instance.
 *
 * Zeroes the allocator structure and wires up the PAGE_ALLOCATOR vtable.
 * Call RtlBuddyAllocatorAddRegion to register one or more usable memory regions.
 *
 * @param[in,out] BuddyAllocator The allocator to initialize.
 *
 * @return STATUS_SUCCESS           Initialization succeeded.
 * @return STATUS_INVALID_PARAMETER BuddyAllocator is NULL.
 **/
STATUS
SYSAPI
RtlBuddyAllocatorInitialize (
    IN OUT BUDDY_ALLOCATOR* BuddyAllocator
    );

/**
 * @brief Registers a contiguous usable memory region with the buddy allocator.
 *
 * Carves per-order free-block bitmap metadata from the end of the page-aligned
 * region (preserving high-order alignment at Base), decomposes the usable span
 * into maximal naturally-aligned blocks, and adds them to the free lists.
 *
 * @param[in,out] BuddyAllocator The initialized allocator.
 * @param[in]     Base           Start virtual address of the memory region.
 * @param[in]     Length         Length of the region in bytes.
 *
 * @return STATUS_SUCCESS           Region was registered.
 * @return STATUS_INVALID_PARAMETER BuddyAllocator is NULL, Length is 0, or range overflows.
 * @return STATUS_NOT_INITIALIZED   BuddyAllocator has not been initialized.
 * @return STATUS_OUT_OF_RESOURCES  Maximum number of regions has been reached.
 * @return STATUS_ALREADY_EXISTS    Region overlaps an already registered region.
 * @return STATUS_BUFFER_TOO_SMALL  Fewer than 2 aligned 4K pages are available.
 **/
STATUS
SYSAPI
RtlBuddyAllocatorAddRegion (
    IN OUT BUDDY_ALLOCATOR* BuddyAllocator,
    IN     UINTN            Base,
    IN     UINTN            Length
    );

EXTERN_C_END
