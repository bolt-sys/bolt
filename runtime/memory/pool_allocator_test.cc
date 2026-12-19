#include <cstdlib>
#include <vector>

#include "runtime/memory/buddy_allocator.h"
#include "runtime/memory/memory.h"
#include "runtime/memory/pool_allocator.h"

#include <catch2/catch_test_macros.hpp>

namespace {
struct AlignedBuffer {
    VOID* Ptr;
    UINTN Size;

    AlignedBuffer (
                   UINTN Align,
                   UINTN Bytes
                   )
        : Ptr (std::aligned_alloc (Align, Bytes)),
        Size (Bytes)
    {
        REQUIRE (Ptr != NULL);
    }

    ~AlignedBuffer (
                    )
    {
        std::free (Ptr);
    }

    AlignedBuffer (
                   const AlignedBuffer &
                   ) = delete;
    AlignedBuffer &
    operator= (
        const AlignedBuffer &
        ) = delete;
};

struct TestBuddy {
    AlignedBuffer   Buffer;
    BUDDY_ALLOCATOR Allocator;

    explicit TestBuddy (
                        UINTN Pages = 256
                        )
        : Buffer ((Pages >= 16) ? (PAGE_SIZE_4K * 16) : PAGE_SIZE_4K, PAGE_SIZE_4K * Pages),
        Allocator {}
    {
        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buffer.Ptr, Buffer.Size) == STATUS_SUCCESS);
    }

    PAGE_ALLOCATOR*
    Base (
        )
    {
        return (PAGE_ALLOCATOR*)&Allocator;
    }
};
} // namespace

TEST_CASE ("RtlPoolAllocatorInitialize and Destroy", "[PoolAllocator]") {
    TestBuddy      Buddy (128);
    POOL_ALLOCATOR Pool { };

    SECTION ("Rejects NULL parameters and uninitialized destroy") {
        REQUIRE (RtlPoolAllocatorInitialize (NULL, Buddy.Base (), POOL_FLAGS_NONE) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlPoolAllocatorInitialize (&Pool, NULL, POOL_FLAGS_NONE) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlPoolAllocatorDestroy (NULL) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlPoolAllocatorDestroy (&Pool) == STATUS_NOT_INITIALIZED);
    }

    SECTION ("Cleans up partial slab caches if BaseAllocator runs out of memory") {
        // 4 raw pages (3 usable) is enough for the first slab cache(s), but far too small for all 7.
        TestBuddy TinyBuddy (4);
        UINTN     InitialFree = TinyBuddy.Allocator.FreePageCount;

        STATUS    Status = RtlPoolAllocatorInitialize (&Pool, TinyBuddy.Base (), POOL_FLAGS_NONE);

        REQUIRE (FAILED (Status));
        REQUIRE (Pool.BaseAllocator == NULL);
        REQUIRE (TinyBuddy.Allocator.FreePageCount == InitialFree);
    }

    SECTION ("Destroy returns all pages to the backing buddy allocator") {
        REQUIRE (RtlPoolAllocatorInitialize (&Pool, Buddy.Base (), POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Buddy.Allocator.FreePageCount < Buddy.Allocator.TotalPages);

        REQUIRE (RtlPoolAllocatorDestroy (&Pool) == STATUS_SUCCESS);
        REQUIRE (Pool.BaseAllocator == NULL);
        REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
    }
}

TEST_CASE ("PoolAllocator slab size classes and 16-byte alignment", "[PoolAllocator]") {
    TestBuddy      Buddy (256);
    POOL_ALLOCATOR Pool { };

    REQUIRE (RtlPoolAllocatorInitialize (&Pool, Buddy.Base (), POOL_FLAGS_NONE) == STATUS_SUCCESS);

    const UINTN    Sizes[] = {
        1, 16, 17, 48, 49, 112, 113, 240, 241, 496, 497, 1008, 1009, 2032
    };

    struct Allocation {
        VOID* Ptr;
        UINTN Size;
        UINT8 Pattern;
    };

    std::vector<Allocation> Allocs;
    UINTN                   ExpectedBytes = 0;

    for (UINTN i = 0; i < ARRAY_SIZE (Sizes); i++) {
        VOID* Ptr = NULL;
        REQUIRE (RtlAllocatePool (&Pool, Sizes[i], POOL_FLAGS_NONE, &Ptr) == STATUS_SUCCESS);
        REQUIRE (Ptr != NULL);
        REQUIRE (IS_ALIGNED ((UINTN)Ptr, 16));

        UINT8 Pattern = (UINT8)(0x10 + i);
        RtlFillMemory (Ptr, Sizes[i], Pattern);
        Allocs.push_back ({ Ptr, Sizes[i], Pattern });
        ExpectedBytes += Sizes[i];
    }

    REQUIRE (Pool.ActiveAllocations == Allocs.size ());
    REQUIRE (Pool.AllocatedBytes == ExpectedBytes);

    // Verify no overlap or corruption across all slab buckets.
    for (const Allocation &Alloc : Allocs) {
        UINT8* Bytes = (UINT8*)Alloc.Ptr;
        for (UINTN j = 0; j < Alloc.Size; j++) {
            REQUIRE (Bytes[j] == Alloc.Pattern);
        }
    }

    for (Allocation &Alloc : Allocs) {
        REQUIRE (RtlFreePool (&Pool, &Alloc.Ptr) == STATUS_SUCCESS);
        REQUIRE (Alloc.Ptr == NULL);
    }

    REQUIRE (Pool.ActiveAllocations == 0);
    REQUIRE (Pool.AllocatedBytes == 0);
    REQUIRE (RtlPoolAllocatorDestroy (&Pool) == STATUS_SUCCESS);
    REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
}

TEST_CASE ("PoolAllocator large allocations bypass slabs and return pages immediately", "[PoolAllocator]") {
    TestBuddy      Buddy (256);
    POOL_ALLOCATOR Pool { };

    REQUIRE (RtlPoolAllocatorInitialize (&Pool, Buddy.Base (), POOL_FLAGS_NONE) == STATUS_SUCCESS);

    UINTN          BaseFree = Buddy.Allocator.FreePageCount;

    const UINTN    LargeSizes[] = { 2033, 4080, 4081, 8192, 65536 };

    struct Allocation {
        VOID* Ptr;
        UINTN Size;
        UINT8 Pattern;
    };

    std::vector<Allocation> Allocs;
    UINTN                   ExpectedBytes = 0;

    for (UINTN i = 0; i < ARRAY_SIZE (LargeSizes); i++) {
        VOID* Ptr = NULL;
        REQUIRE (RtlAllocatePool (&Pool, LargeSizes[i], POOL_FLAGS_NONE, &Ptr) == STATUS_SUCCESS);
        REQUIRE (Ptr != NULL);
        REQUIRE (IS_ALIGNED ((UINTN)Ptr, 16));

        UINT8 Pattern = (UINT8)(0xA0 + i);
        RtlFillMemory (Ptr, LargeSizes[i], Pattern);
        Allocs.push_back ({ Ptr, LargeSizes[i], Pattern });
        ExpectedBytes += LargeSizes[i];
    }

    REQUIRE (Pool.ActiveAllocations == Allocs.size ());
    REQUIRE (Pool.AllocatedBytes == ExpectedBytes);
    REQUIRE (Buddy.Allocator.FreePageCount < BaseFree);

    for (const Allocation &Alloc : Allocs) {
        UINT8* Bytes = (UINT8*)Alloc.Ptr;
        for (UINTN j = 0; j < Alloc.Size; j++) {
            REQUIRE (Bytes[j] == Alloc.Pattern);
        }
    }

    for (Allocation &Alloc : Allocs) {
        REQUIRE (RtlFreePool (&Pool, &Alloc.Ptr) == STATUS_SUCCESS);
        REQUIRE (Alloc.Ptr == NULL);
    }

    REQUIRE (Pool.ActiveAllocations == 0);
    REQUIRE (Pool.AllocatedBytes == 0);
    REQUIRE (Buddy.Allocator.FreePageCount == BaseFree);

    REQUIRE (RtlPoolAllocatorDestroy (&Pool) == STATUS_SUCCESS);
    REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
}

TEST_CASE ("PoolAllocator zeroing flags", "[PoolAllocator]") {
    SECTION ("Per-call POOL_FLAGS_ZERO zeroes dirty small and large allocations") {
        TestBuddy      Buddy (256);
        POOL_ALLOCATOR Pool { };

        REQUIRE (RtlPoolAllocatorInitialize (&Pool, Buddy.Base (), POOL_FLAGS_NONE) == STATUS_SUCCESS);

        // Dirty a slab slot and free it.
        VOID* Small = NULL;

        REQUIRE (RtlAllocatePool (&Pool, 48, POOL_FLAGS_NONE, &Small) == STATUS_SUCCESS);
        RtlFillMemory (Small, 48, 0xCC);
        REQUIRE (RtlFreePool (&Pool, &Small) == STATUS_SUCCESS);

        REQUIRE (RtlAllocatePool (&Pool, 48, POOL_FLAGS_ZERO, &Small) == STATUS_SUCCESS);
        for (UINTN i = 0; i < 48; i++) {
            REQUIRE (((UINT8*)Small)[i] == 0);
        }

        REQUIRE (RtlFreePool (&Pool, &Small) == STATUS_SUCCESS);

        // Dirty a large allocation and free it.
        VOID* Large = NULL;

        REQUIRE (RtlAllocatePool (&Pool, 8192, POOL_FLAGS_NONE, &Large) == STATUS_SUCCESS);
        RtlFillMemory (Large, 8192, 0xDD);
        REQUIRE (RtlFreePool (&Pool, &Large) == STATUS_SUCCESS);

        REQUIRE (RtlAllocatePool (&Pool, 8192, POOL_FLAGS_ZERO, &Large) == STATUS_SUCCESS);
        for (UINTN i = 0; i < 8192; i++) {
            REQUIRE (((UINT8*)Large)[i] == 0);
        }

        REQUIRE (RtlFreePool (&Pool, &Large) == STATUS_SUCCESS);

        REQUIRE (RtlPoolAllocatorDestroy (&Pool) == STATUS_SUCCESS);
    }

    SECTION ("Pool-wide POOL_FLAGS_ZERO zeroes on allocate and free") {
        TestBuddy      Buddy (256);
        POOL_ALLOCATOR Pool { };

        REQUIRE (RtlPoolAllocatorInitialize (&Pool, Buddy.Base (), POOL_FLAGS_ZERO) == STATUS_SUCCESS);

        VOID*          Ptr = NULL;

        REQUIRE (RtlAllocatePool (&Pool, 64, POOL_FLAGS_NONE, &Ptr) == STATUS_SUCCESS);
        for (UINTN i = 0; i < 64; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == 0);
        }

        RtlFillMemory (Ptr, 64, 0x5A);
        VOID* Saved = Ptr;

        REQUIRE (RtlFreePool (&Pool, &Ptr) == STATUS_SUCCESS);

        // Payload should have been wiped on free before returning to the slab.
        for (UINTN i = 0; i < 64; i++) {
            REQUIRE (((UINT8*)Saved)[i] == 0);
        }

        REQUIRE (RtlPoolAllocatorDestroy (&Pool) == STATUS_SUCCESS);
        REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
    }
}

TEST_CASE ("RtlReallocatePool matrix", "[PoolAllocator]") {
    TestBuddy      Buddy (256);
    POOL_ALLOCATOR Pool { };

    REQUIRE (RtlPoolAllocatorInitialize (&Pool, Buddy.Base (), POOL_FLAGS_NONE) == STATUS_SUCCESS);

    SECTION ("NULL and zero size edge cases") {
        VOID* Ptr = NULL;

        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 0, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Ptr == NULL);

        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 32, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Ptr != NULL);
        REQUIRE (Pool.ActiveAllocations == 1);
        REQUIRE (Pool.AllocatedBytes == 32);

        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 0, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Ptr == NULL);
        REQUIRE (Pool.ActiveAllocations == 0);
        REQUIRE (Pool.AllocatedBytes == 0);
    }

    SECTION ("In-place grow and shrink within same slab bucket") {
        VOID* Ptr = NULL;

        REQUIRE (RtlAllocatePool (&Pool, 20, POOL_FLAGS_NONE, &Ptr) == STATUS_SUCCESS);
        RtlFillMemory (Ptr, 20, 0x42);

        VOID* Original = Ptr;

        // 20+16=36 and 40+16=56 both fit in the 64-byte slab bucket.
        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 40, POOL_FLAGS_ZERO) == STATUS_SUCCESS);
        REQUIRE (Ptr == Original);
        REQUIRE (Pool.AllocatedBytes == 40);

        for (UINTN i = 0; i < 20; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == 0x42);
        }

        for (UINTN i = 20; i < 40; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == 0);
        }

        // Shrink inside the same bucket (24+16=40 -> 64-byte bucket).
        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 24, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Ptr == Original);
        REQUIRE (Pool.AllocatedBytes == 24);
        for (UINTN i = 0; i < 20; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == 0x42);
        }

        REQUIRE (RtlFreePool (&Pool, &Ptr) == STATUS_SUCCESS);
    }

    SECTION ("Grow across slab classes, slab to large, and shrink large to slab") {
        VOID* Ptr = NULL;

        REQUIRE (RtlAllocatePool (&Pool, 24, POOL_FLAGS_NONE, &Ptr) == STATUS_SUCCESS);
        for (UINTN i = 0; i < 24; i++) {
            ((UINT8*)Ptr)[i] = (UINT8)i;
        }

        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 200, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Pool.AllocatedBytes == 200);
        for (UINTN i = 0; i < 24; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == (UINT8)i);
        }

        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 1500, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Pool.AllocatedBytes == 1500);
        for (UINTN i = 0; i < 24; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == (UINT8)i);
        }

        // Slab -> Large.
        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 10000, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Pool.AllocatedBytes == 10000);
        for (UINTN i = 0; i < 24; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == (UINT8)i);
        }

        // Large -> Slab.
        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 50, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Pool.AllocatedBytes == 50);
        for (UINTN i = 0; i < 24; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == (UINT8)i);
        }

        REQUIRE (RtlFreePool (&Pool, &Ptr) == STATUS_SUCCESS);
    }

    SECTION ("In-place large realloc within same page count and cross-page grow") {
        VOID* Ptr = NULL;

        REQUIRE (RtlAllocatePool (&Pool, 5000, POOL_FLAGS_NONE, &Ptr) == STATUS_SUCCESS);
        RtlFillMemory (Ptr, 5000, 0x77);
        VOID* Original = Ptr;

        // Both 5000+16 and 6000+16 occupy 2 pages.
        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 6000, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Ptr == Original);
        REQUIRE (Pool.AllocatedBytes == 6000);
        for (UINTN i = 0; i < 5000; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == 0x77);
        }

        // 20000+16 requires 5 pages -> moves.
        REQUIRE (RtlReallocatePool (&Pool, &Ptr, 20000, POOL_FLAGS_NONE) == STATUS_SUCCESS);
        REQUIRE (Pool.AllocatedBytes == 20000);
        for (UINTN i = 0; i < 5000; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == 0x77);
        }

        REQUIRE (RtlFreePool (&Pool, &Ptr) == STATUS_SUCCESS);
    }

    SECTION ("Failed reallocate preserves original pointer and data") {
        VOID* Ptr = NULL;

        REQUIRE (RtlAllocatePool (&Pool, 32, POOL_FLAGS_NONE, &Ptr) == STATUS_SUCCESS);
        RtlFillMemory (Ptr, 32, 0x99);
        VOID* Original = Ptr;

        REQUIRE (RtlReallocatePool (&Pool, &Ptr, UINTN_MAX - 1, POOL_FLAGS_NONE) == STATUS_OUT_OF_MEMORY);
        REQUIRE (Ptr == Original);
        REQUIRE (Pool.ActiveAllocations == 1);
        REQUIRE (Pool.AllocatedBytes == 32);

        REQUIRE (RtlReallocatePool (&Pool, &Ptr, PAGE_SIZE_4K * 1024, POOL_FLAGS_NONE) == STATUS_OUT_OF_MEMORY);
        REQUIRE (Ptr == Original);
        for (UINTN i = 0; i < 32; i++) {
            REQUIRE (((UINT8*)Ptr)[i] == 0x99);
        }

        REQUIRE (RtlFreePool (&Pool, &Ptr) == STATUS_SUCCESS);
    }

    REQUIRE (RtlPoolAllocatorDestroy (&Pool) == STATUS_SUCCESS);
    REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
}

TEST_CASE ("PoolAllocator error handling and double-free protection", "[PoolAllocator]") {
    TestBuddy      Buddy (256);
    POOL_ALLOCATOR Uninitialized { };
    VOID*          Ptr = NULL;

    REQUIRE (RtlAllocatePool (&Uninitialized, 16, POOL_FLAGS_NONE, &Ptr) == STATUS_NOT_INITIALIZED);
    REQUIRE (RtlReallocatePool (&Uninitialized, &Ptr, 16, POOL_FLAGS_NONE) == STATUS_NOT_INITIALIZED);
    Ptr = (VOID*)0x1000;
    REQUIRE (RtlFreePool (&Uninitialized, &Ptr) == STATUS_NOT_INITIALIZED);

    POOL_ALLOCATOR Pool { };

    REQUIRE (RtlPoolAllocatorInitialize (&Pool, Buddy.Base (), POOL_FLAGS_NONE) == STATUS_SUCCESS);

    Ptr = (VOID*)0x1234;
    REQUIRE (RtlAllocatePool (&Pool, 0, POOL_FLAGS_NONE, &Ptr) == STATUS_INVALID_PARAMETER);
    REQUIRE (Ptr == NULL);
    REQUIRE (RtlAllocatePool (&Pool, 16, POOL_FLAGS_NONE, NULL) == STATUS_INVALID_PARAMETER);
    REQUIRE (RtlAllocatePool (&Pool, UINTN_MAX - 8, POOL_FLAGS_NONE, &Ptr) == STATUS_OUT_OF_MEMORY);
    REQUIRE (Ptr == NULL);

    VOID* Misaligned = (VOID*)0x1004;

    REQUIRE (RtlFreePool (&Pool, &Misaligned) == STATUS_INVALID_ALIGNMENT);

    // Double-free of slab allocation.
    VOID* Small = NULL;

    REQUIRE (RtlAllocatePool (&Pool, 32, POOL_FLAGS_NONE, &Small) == STATUS_SUCCESS);
    VOID* SavedSmall = Small;

    REQUIRE (RtlFreePool (&Pool, &Small) == STATUS_SUCCESS);
    REQUIRE (Small == NULL);
    REQUIRE (RtlFreePool (&Pool, &SavedSmall) == STATUS_INVALID_ADDRESS);
    REQUIRE (Pool.ActiveAllocations == 0);
    REQUIRE (Pool.AllocatedBytes == 0);

    // Double-free of large allocation.
    UINTN BaseFree = Buddy.Allocator.FreePageCount;
    VOID* Large    = NULL;

    REQUIRE (RtlAllocatePool (&Pool, 8192, POOL_FLAGS_NONE, &Large) == STATUS_SUCCESS);
    VOID* SavedLarge = Large;

    REQUIRE (RtlFreePool (&Pool, &Large) == STATUS_SUCCESS);
    REQUIRE (Large == NULL);
    REQUIRE (Buddy.Allocator.FreePageCount == BaseFree);
    REQUIRE (RtlFreePool (&Pool, &SavedLarge) == STATUS_INVALID_ADDRESS);
    REQUIRE (Pool.ActiveAllocations == 0);
    REQUIRE (Pool.AllocatedBytes == 0);
    REQUIRE (Buddy.Allocator.FreePageCount == BaseFree);

    REQUIRE (RtlPoolAllocatorDestroy (&Pool) == STATUS_SUCCESS);
    REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
}
