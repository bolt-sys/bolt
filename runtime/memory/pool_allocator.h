/**
 * @file pool_allocator.h
 * @brief Freestanding Pool Allocator (Bump -> Buddy -> Slab -> Pool).
 *
 * Uses power-of-2 SLAB_CACHE buckets (32..2048 bytes including the 16-byte header)
 * for small/medium allocations and delegates larger allocations directly to the
 * underlying PAGE_ALLOCATOR. All returned pointers are 16-byte aligned.
 */
#pragma once

#include "runtime/memory/page_allocator.h"
#include "runtime/memory/slab_allocator.h"
#include "runtime/status.h"
#include "runtime/types.h"

EXTERN_C_START

#define POOL_FLAGS_NONE    0U
#define POOL_FLAGS_ZERO    BIT(0)

#define POOL_CACHE_COUNT   7U // Slot sizes: 32, 64, 128, 256, 512, 1024, 2048
#define POOL_MIN_SLAB_SIZE 32U
#define POOL_MAX_SLAB_SIZE 2048U

#define POOL_HEADER_MAGIC  0x4C4F4F50U // "POOL"
#define POOL_LARGE_ALLOC   0xFFFFFFFFU

typedef struct _POOL_HEADER {
    UINT32 Magic;
    UINT32 CacheIndex;
    UINT64 Size;
} POOL_HEADER;

STATIC_ASSERT (sizeof (POOL_HEADER) == 16, "Invalid size for POOL_HEADER");

typedef struct _POOL_ALLOCATOR {
    PAGE_ALLOCATOR* BaseAllocator;
    SLAB_CACHE*     Caches[POOL_CACHE_COUNT];
    UINTN           Flags;
    UINTN           ActiveAllocations;
    UINTN           AllocatedBytes;
} POOL_ALLOCATOR;

/**
 * @brief Initializes a Pool Allocator instance.
 *
 * Creates the power-of-2 slab caches backed by BaseAllocator.
 *
 * @param[out] Pool          The pool allocator instance to initialize.
 * @param[in]  BaseAllocator The backing page allocator.
 * @param[in]  Flags         Default flags applied to all operations (e.g. POOL_FLAGS_ZERO).
 *
 * @return STATUS_SUCCESS           Initialization succeeded.
 * @return STATUS_INVALID_PARAMETER Pool or BaseAllocator is NULL.
 * @return STATUS_OUT_OF_MEMORY     Failed to allocate internal slab caches.
 **/
STATUS
SYSAPI
RtlPoolAllocatorInitialize (
    OUT POOL_ALLOCATOR* Pool,
    IN  PAGE_ALLOCATOR* BaseAllocator,
    IN  UINTN           Flags
    );

/**
 * @brief Destroys a Pool Allocator and releases its slab caches.
 *
 * @param[in,out] Pool The pool allocator instance to destroy.
 *
 * @return STATUS_SUCCESS           Destruction succeeded.
 * @return STATUS_INVALID_PARAMETER Pool is NULL.
 * @return STATUS_NOT_INITIALIZED   Pool has not been initialized.
 **/
STATUS
SYSAPI
RtlPoolAllocatorDestroy (
    IN OUT POOL_ALLOCATOR* Pool
    );

/**
 * @brief Allocates a 16-byte aligned memory block of Size bytes from the pool.
 *
 * @param[in,out] Pool    The pool allocator instance.
 * @param[in]     Size    Number of payload bytes to allocate (must be > 0).
 * @param[in]     Flags   Per-call flags (e.g. POOL_FLAGS_ZERO).
 * @param[out]    Address Receives the allocated pointer (NULL on failure).
 *
 * @return STATUS_SUCCESS           Allocation succeeded.
 * @return STATUS_INVALID_PARAMETER Pool/Address is NULL or Size is 0.
 * @return STATUS_NOT_INITIALIZED   Pool has not been initialized.
 * @return STATUS_OUT_OF_MEMORY     Not enough memory or Size overflows.
 **/
STATUS
SYSAPI
RtlAllocatePool (
    IN OUT POOL_ALLOCATOR* Pool,
    IN     UINTN           Size,
    IN     UINTN           Flags,
    OUT    VOID**          Address
    );

/**
 * @brief Resizes a previously allocated pool block (or allocates/frees on NULL/0).
 *
 * Reuses the block in place when the new size stays in the same slab bucket or
 * page count. On failure, *Address and its existing contents remain untouched.
 *
 * @param[in,out] Pool    The pool allocator instance.
 * @param[in,out] Address Pointer to the existing block (may be *Address == NULL).
 * @param[in]     NewSize Desired payload size in bytes (0 frees the block).
 * @param[in]     Flags   Per-call flags (e.g. POOL_FLAGS_ZERO).
 *
 * @return STATUS_SUCCESS           Reallocation succeeded.
 * @return STATUS_INVALID_PARAMETER Pool or Address is NULL.
 * @return STATUS_NOT_INITIALIZED   Pool has not been initialized.
 * @return STATUS_INVALID_ALIGNMENT *Address is not 16-byte aligned.
 * @return STATUS_INVALID_ADDRESS   *Address has a corrupted or invalid header.
 * @return STATUS_OUT_OF_MEMORY     Not enough memory or NewSize overflows.
 **/
STATUS
SYSAPI
RtlReallocatePool (
    IN OUT POOL_ALLOCATOR* Pool,
    IN OUT VOID**          Address,
    IN     UINTN           NewSize,
    IN     UINTN           Flags
    );

/**
 * @brief Frees a previously allocated pool block and sets *Address to NULL on success.
 *
 * @param[in,out] Pool    The pool allocator instance.
 * @param[in,out] Address Pointer to the allocated block.
 *
 * @return STATUS_SUCCESS           Free succeeded.
 * @return STATUS_INVALID_PARAMETER Pool, Address, or *Address is NULL.
 * @return STATUS_NOT_INITIALIZED   Pool has not been initialized.
 * @return STATUS_INVALID_ALIGNMENT *Address is not 16-byte aligned.
 * @return STATUS_INVALID_ADDRESS   *Address has a corrupted or already-freed header.
 **/
STATUS
SYSAPI
RtlFreePool (
    IN OUT POOL_ALLOCATOR* Pool,
    IN OUT VOID**          Address
    );

EXTERN_C_END
