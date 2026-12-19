#include <cstdlib>

#include "runtime/memory/bump_allocator.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE ("AllocatePages", "[BumpAllocator]") {
    BUMP_ALLOCATOR allocator { };

    SECTION ("Make sure allocator cannot be NULL") {
        STATUS status = RtlBumpAllocatorInitialize (NULL);

        REQUIRE (status == STATUS_INVALID_PARAMETER);
    }

    RtlBumpAllocatorInitialize (&allocator);

    //
    // Setup code
    //
    allocator.bumpers[0].heap_start = (UINTN)std::aligned_alloc (PAGE_SIZE_4K, PAGE_SIZE_4K);
    allocator.bumpers[0].heap_end   = allocator.bumpers[0].heap_start + PAGE_SIZE_4K;
    allocator.bumpers[0].next       = allocator.bumpers[0].heap_start;

    allocator.bumpers[1].heap_start = (UINTN)std::aligned_alloc (PAGE_SIZE_4K, PAGE_SIZE_4K * 2);
    allocator.bumpers[1].heap_end   = allocator.bumpers[1].heap_start + PAGE_SIZE_4K * 2;
    allocator.bumpers[1].next       = allocator.bumpers[1].heap_start;

    REQUIRE (allocator.bumpers[0].heap_start != 0);
    REQUIRE (allocator.bumpers[1].heap_start != 0);

    SECTION ("Make sure we cannot allocate using NULL as Self") {
        VOID*  address = NULL;
        STATUS status  = allocator.AllocatePages (NULL, &address, 1, PAGE_SIZE_4K);

        REQUIRE (address == NULL);
        REQUIRE (status == STATUS_NOT_INITIALIZED);
    }

    SECTION ("Allocates 4K page") {
        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&allocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (allocator.bumpers[0].next == allocator.bumpers[0].heap_end);
        REQUIRE (address != NULL);
        REQUIRE (address == (VOID*)allocator.bumpers[0].heap_start);
    }

    SECTION ("Allocate multiple pages") {
        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&allocator, &address, 2, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (allocator.bumpers[1].next == allocator.bumpers[1].heap_end);
        REQUIRE (address != NULL);
        REQUIRE (address == (VOID*)allocator.bumpers[1].heap_start);
    }

    SECTION ("Making sure we cannot over-allocate") {
        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&allocator, &address, PAGE_SIZE_4K, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_OUT_OF_MEMORY);
        REQUIRE (address == NULL);
    }

    SECTION ("Try unaligned pages") {
        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&allocator, &address, 1, 1025);

        REQUIRE (status == STATUS_INVALID_ALIGNMENT);
        REQUIRE (address == NULL);
    }

    SECTION ("Make sure zero pages are not allocated") {
        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&allocator, &address, 0, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_INVALID_PARAMETER);
        REQUIRE (address == NULL);
    }

    SECTION ("Make sure NULL Address is not allocated") {
        STATUS status = PA_ALLOCATE (&allocator, NULL, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_INVALID_PARAMETER);
    }

    SECTION ("Allocate multiple pages, multiple times") {
        VOID*  address = NULL;
        STATUS status;

        // First allocation, this is guaranteed to succeed
        status = PA_ALLOCATE (&allocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (address != NULL);
        REQUIRE (address == (VOID*)allocator.bumpers[0].heap_start);
        REQUIRE (allocator.bumpers[0].next == allocator.bumpers[0].heap_end);

        // Second allocation, this is also guaranteed, but we must be on the second bumper
        status = PA_ALLOCATE (&allocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (address != NULL);
        REQUIRE (address == (VOID*)allocator.bumpers[1].heap_start);

        // Same as above, but we should reach the end of the second bumper
        status = PA_ALLOCATE (&allocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (address != NULL);
        REQUIRE (address == (VOID*)(allocator.bumpers[1].heap_start + PAGE_SIZE_4K));
        REQUIRE (allocator.bumpers[1].next == allocator.bumpers[1].heap_end);

        // Third allocation, this should fail as we have no more bumpers available.
        status = PA_ALLOCATE (&allocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_OUT_OF_MEMORY);
        REQUIRE (address == NULL);
    }

    SECTION ("Aligns unaligned bumper next pointer for 4K and 2M allocations") {
        VOID* unalignedBuf = std::aligned_alloc (PAGE_SIZE_2M, PAGE_SIZE_2M * 2);

        REQUIRE (unalignedBuf != NULL);

        allocator.bumpers[0].heap_start = (UINTN)unalignedBuf + 0x123;
        allocator.bumpers[0].heap_end   = (UINTN)unalignedBuf + (PAGE_SIZE_2M * 2);
        allocator.bumpers[0].next       = allocator.bumpers[0].heap_start;
        allocator.bumpers[1].heap_start = 0;

        VOID*  addr4k = NULL;
        STATUS status = PA_ALLOCATE (&allocator, &addr4k, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (IS_ALIGNED ((UINTN)addr4k, PAGE_SIZE_4K));
        REQUIRE ((UINTN)addr4k == ALIGN_UP (allocator.bumpers[0].heap_start, PAGE_SIZE_4K));

        VOID* addr2m = NULL;

        status = PA_ALLOCATE (&allocator, &addr2m, 1, PAGE_SIZE_2M);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (IS_ALIGNED ((UINTN)addr2m, PAGE_SIZE_2M));
        REQUIRE ((UINTN)addr2m == ((UINTN)unalignedBuf + PAGE_SIZE_2M));

        std::free (unalignedBuf);
        // Clear so teardown doesn't double-free
        allocator.bumpers[0].heap_start = 0;
        allocator.bumpers[1].heap_start = 0;
    }

    SECTION ("Does not read out of bounds when all MAXIMUM_BUMPERS slots are full") {
        BUMP_ALLOCATOR fullAllocator { };

        RtlBumpAllocatorInitialize (&fullAllocator);

        for (UINTN i = 0; i < MAXIMUM_BUMPERS; i++) {
            fullAllocator.bumpers[i].heap_start = (UINTN)0x100000 + (i * PAGE_SIZE_4K);
            fullAllocator.bumpers[i].heap_end   = fullAllocator.bumpers[i].heap_start + PAGE_SIZE_4K;
            fullAllocator.bumpers[i].next       = fullAllocator.bumpers[i].heap_end;
        }

        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&fullAllocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_OUT_OF_MEMORY);
        REQUIRE (address == NULL);
    }

    SECTION ("Guards against integer overflow in Size and Next") {
        BUMP_ALLOCATOR overflowAllocator { };

        RtlBumpAllocatorInitialize (&overflowAllocator);

        overflowAllocator.bumpers[0].heap_start = UINTN_MAX - 0x2000;
        overflowAllocator.bumpers[0].heap_end   = UINTN_MAX;
        overflowAllocator.bumpers[0].next       = UINTN_MAX - 0x100;

        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&overflowAllocator, &address, (UINTN_MAX / PAGE_SIZE_4K) + 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_OUT_OF_MEMORY);
        REQUIRE (address == NULL);
        REQUIRE (overflowAllocator.bumpers[0].next == UINTN_MAX - 0x100);

        status = PA_ALLOCATE (&overflowAllocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_OUT_OF_MEMORY);
        REQUIRE (address == NULL);
        REQUIRE (overflowAllocator.bumpers[0].next == UINTN_MAX - 0x100);
    }

    SECTION ("PA_ALLOCATE and PA_FREE evaluate allocator expression once") {
        UINTN evalCount = 0;
        auto  getAlloc  = [&]() -> BUMP_ALLOCATOR* {
                              evalCount++;
                              return &allocator;
                          };

        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (getAlloc (), &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (evalCount == 1);

        status = PA_FREE (getAlloc (), &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (evalCount == 2);
    }

    //
    // Cleanup code
    //
    std::free ((VOID*)allocator.bumpers[0].heap_start);
    std::free ((VOID*)allocator.bumpers[1].heap_start);
}

// Just in case
TEST_CASE ("FreePages", "[BumpAllocator]") {
    BUMP_ALLOCATOR allocator { };

    SECTION ("Make sure allocator cannot be NULL") {
        STATUS status = RtlBumpAllocatorInitialize (NULL);

        REQUIRE (status == STATUS_INVALID_PARAMETER);
    }

    RtlBumpAllocatorInitialize (&allocator);

    // Setup code
    allocator.bumpers[0].heap_start = (UINTN)std::aligned_alloc (PAGE_SIZE_4K, PAGE_SIZE_4K);
    allocator.bumpers[0].heap_end   = allocator.bumpers[0].heap_start + PAGE_SIZE_4K;
    allocator.bumpers[0].next       = allocator.bumpers[0].heap_start;

    allocator.bumpers[1].heap_start = (UINTN)std::aligned_alloc (PAGE_SIZE_4K, PAGE_SIZE_4K * 2);
    allocator.bumpers[1].heap_end   = allocator.bumpers[1].heap_start + PAGE_SIZE_4K * 2;
    allocator.bumpers[1].next       = allocator.bumpers[1].heap_start;

    REQUIRE (allocator.bumpers[0].heap_start != 0);
    REQUIRE (allocator.bumpers[1].heap_start != 0);

    SECTION ("Make sure we cannot free while using NULL as Self") {
        STATUS status = allocator.FreePages (NULL, NULL, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_NOT_INITIALIZED);
    }

    SECTION ("Free should always succeed") {
        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&allocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);

        status = PA_FREE (&allocator, &address, 1, PAGE_SIZE_4K);
        REQUIRE (status == STATUS_SUCCESS);
        REQUIRE (address == NULL);
    }

    SECTION ("Free cannot be NULL") {
        STATUS status = PA_FREE (&allocator, NULL, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_INVALID_PARAMETER);
    }

    SECTION ("Free cannot be zero") {
        VOID*  address = NULL;
        STATUS status  = PA_ALLOCATE (&allocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_SUCCESS);

        status = PA_FREE (&allocator, &address, 0, PAGE_SIZE_4K);
        REQUIRE (status == STATUS_INVALID_PARAMETER);
    }

    SECTION ("Free rejects invalid Align and misaligned Address") {
        VOID*  address = (VOID*)allocator.bumpers[0].heap_start;
        STATUS status  = PA_FREE (&allocator, &address, 1, 1025);

        REQUIRE (status == STATUS_INVALID_ALIGNMENT);

        address = (VOID*)(allocator.bumpers[0].heap_start + 16);
        status  = PA_FREE (&allocator, &address, 1, PAGE_SIZE_4K);

        REQUIRE (status == STATUS_INVALID_ALIGNMENT);
    }

    std::free ((VOID*)allocator.bumpers[0].heap_start);
    std::free ((VOID*)allocator.bumpers[1].heap_start);
}
