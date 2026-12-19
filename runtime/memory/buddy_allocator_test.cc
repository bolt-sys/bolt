#include <algorithm>
#include <cstdlib>
#include <set>
#include <vector>

#include "runtime/memory/buddy_allocator.h"
#include "runtime/memory/memory.h"
#include "runtime/memory/slab_allocator.h"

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
} // namespace

TEST_CASE ("RtlBuddyAllocatorInitialize and AddRegion", "[BuddyAllocator]") {
    BUDDY_ALLOCATOR Allocator { };

    SECTION ("Rejects NULL allocator") {
        REQUIRE (RtlBuddyAllocatorInitialize (NULL) == STATUS_INVALID_PARAMETER);
    }

    SECTION ("Rejects invalid AddRegion arguments") {
        AlignedBuffer Buf (PAGE_SIZE_4K, PAGE_SIZE_4K * 8);

        REQUIRE (RtlBuddyAllocatorAddRegion (NULL, (UINTN)Buf.Ptr, Buf.Size) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr, Buf.Size) == STATUS_NOT_INITIALIZED);

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);

        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr, 0) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, UINTN_MAX - 0x100, 0x200) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr, PAGE_SIZE_4K) == STATUS_BUFFER_TOO_SMALL);
    }

    SECTION ("Rejects overlapping regions") {
        AlignedBuffer Buf (PAGE_SIZE_4K, PAGE_SIZE_4K * 16);

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);

        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr, PAGE_SIZE_4K * 8) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr + (PAGE_SIZE_4K * 4), PAGE_SIZE_4K * 8) == STATUS_ALREADY_EXISTS);
        REQUIRE (Allocator.RegionCount == 1);
    }

    SECTION ("Rejects exceeding BUDDY_MAXIMUM_REGIONS") {
        std::vector<AlignedBuffer*> Buffers;

        Buffers.reserve (BUDDY_MAXIMUM_REGIONS + 1);

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);

        for (UINTN i = 0; i < BUDDY_MAXIMUM_REGIONS; i++) {
            AlignedBuffer* Buf = new AlignedBuffer (PAGE_SIZE_4K, PAGE_SIZE_4K * 4);
            Buffers.push_back (Buf);
            REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf->Ptr, Buf->Size) == STATUS_SUCCESS);
        }

        AlignedBuffer Extra (PAGE_SIZE_4K, PAGE_SIZE_4K * 4);

        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Extra.Ptr, Extra.Size) == STATUS_OUT_OF_RESOURCES);

        for (AlignedBuffer* Buf : Buffers) {
            delete Buf;
        }
    }

    SECTION ("Aligns unaligned Base and Length inward") {
        AlignedBuffer Buf (PAGE_SIZE_4K, PAGE_SIZE_4K * 8);

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);

        UINTN         RawBase = (UINTN)Buf.Ptr + 123;
        UINTN         RawLen  = Buf.Size - 300;
        STATUS        Status  = RtlBuddyAllocatorAddRegion (&Allocator, RawBase, RawLen);

        REQUIRE (Status == STATUS_SUCCESS);
        REQUIRE (IS_ALIGNED (Allocator.Regions[0].UsableStart, PAGE_SIZE_4K));
        REQUIRE (IS_ALIGNED (Allocator.Regions[0].UsableEnd, PAGE_SIZE_4K));
        REQUIRE (Allocator.Regions[0].UsableStart >= RawBase);
        REQUIRE (Allocator.Regions[0].UsableEnd <= RawBase + RawLen);
    }

    SECTION ("Sums TotalPages and FreePageCount across multiple regions") {
        AlignedBuffer Buf1 (PAGE_SIZE_4K, PAGE_SIZE_4K * 8);
        AlignedBuffer Buf2 (PAGE_SIZE_4K, PAGE_SIZE_4K * 12);

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf1.Ptr, Buf1.Size) == STATUS_SUCCESS);
        UINTN         FirstTotal = Allocator.TotalPages;

        REQUIRE (FirstTotal == 7); // 8 raw - 1 metadata page

        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf2.Ptr, Buf2.Size) == STATUS_SUCCESS);
        REQUIRE (Allocator.RegionCount == 2);
        REQUIRE (Allocator.TotalPages == 18); // 7 + (12 - 1)
        REQUIRE (Allocator.FreePageCount == Allocator.TotalPages);
    }
}

TEST_CASE ("BuddyAllocator allocation, splitting, and coalescing", "[BuddyAllocator]") {
    BUDDY_ALLOCATOR Allocator { };
    AlignedBuffer   Buf (PAGE_SIZE_4K * 32, PAGE_SIZE_4K * 32);

    REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);
    REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr, Buf.Size) == STATUS_SUCCESS);

    UINTN Total = Allocator.TotalPages;

    REQUIRE (Total == 31); // 32 raw - 1 metadata page

    SECTION ("Allocates all 4K pages distinctly and coalesces back in reverse order") {
        std::vector<VOID*> Pages;
        std::set<UINTN>    Seen;

        for (UINTN i = 0; i < Total; i++) {
            VOID*  Addr   = NULL;
            STATUS Status = PA_ALLOCATE (&Allocator, &Addr, 1, PAGE_SIZE_4K);
            REQUIRE (Status == STATUS_SUCCESS);
            REQUIRE (Addr != NULL);
            REQUIRE (IS_ALIGNED ((UINTN)Addr, PAGE_SIZE_4K));
            REQUIRE (Seen.insert ((UINTN)Addr).second);

            RtlFillMemory (Addr, PAGE_SIZE_4K, (UINT8)(i & 0xFF));
            Pages.push_back (Addr);
        }

        REQUIRE (Allocator.FreePageCount == 0);

        VOID* Overflow = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &Overflow, 1, PAGE_SIZE_4K) == STATUS_OUT_OF_MEMORY);
        REQUIRE (Overflow == NULL);

        // Free in reverse order.
        for (auto It = Pages.rbegin (); It != Pages.rend (); ++It) {
            VOID* Addr = *It;
            REQUIRE (PA_FREE (&Allocator, &Addr, 1, PAGE_SIZE_4K) == STATUS_SUCCESS);
            REQUIRE (Addr == NULL);
        }

        REQUIRE (Allocator.FreePageCount == Total);

        // Confirm coalescing back up to a 16-page block (order 4).
        VOID* Big = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &Big, 16, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (Big != NULL);
        REQUIRE (IS_ALIGNED ((UINTN)Big, PAGE_SIZE_4K * 16));
        REQUIRE (PA_FREE (&Allocator, &Big, 16, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (Allocator.FreePageCount == Total);
    }

    SECTION ("Coalesces back when freed in interleaved order") {
        std::vector<VOID*> Pages;

        for (UINTN i = 0; i < Total; i++) {
            VOID* Addr = NULL;
            REQUIRE (PA_ALLOCATE (&Allocator, &Addr, 1, PAGE_SIZE_4K) == STATUS_SUCCESS);
            Pages.push_back (Addr);
        }

        // Free evens first, then odds.
        for (UINTN i = 0; i < Total; i += 2) {
            VOID* Addr = Pages[i];
            REQUIRE (PA_FREE (&Allocator, &Addr, 1, PAGE_SIZE_4K) == STATUS_SUCCESS);
        }

        for (UINTN i = 1; i < Total; i += 2) {
            VOID* Addr = Pages[i];
            REQUIRE (PA_FREE (&Allocator, &Addr, 1, PAGE_SIZE_4K) == STATUS_SUCCESS);
        }

        REQUIRE (Allocator.FreePageCount == Total);

        VOID* Big = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &Big, 16, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (Big != NULL);
        REQUIRE (PA_FREE (&Allocator, &Big, 16, PAGE_SIZE_4K) == STATUS_SUCCESS);
    }

    SECTION ("Non-power-of-2 multi-page allocations return leftover tail accurately") {
        const UINTN RequestCounts[] = { 3, 5, 7 };

        for (UINTN Count : RequestCounts) {
            VOID* Multi = NULL;
            REQUIRE (PA_ALLOCATE (&Allocator, &Multi, Count, PAGE_SIZE_4K) == STATUS_SUCCESS);
            REQUIRE (Multi != NULL);
            REQUIRE (Allocator.FreePageCount == Total - Count);

            // Drain every remaining single page.
            std::vector<VOID*> Rest;
            for (UINTN i = 0; i < Total - Count; i++) {
                VOID* Page = NULL;
                REQUIRE (PA_ALLOCATE (&Allocator, &Page, 1, PAGE_SIZE_4K) == STATUS_SUCCESS);
                Rest.push_back (Page);
            }

            REQUIRE (Allocator.FreePageCount == 0);

            VOID* Extra = NULL;
            REQUIRE (PA_ALLOCATE (&Allocator, &Extra, 1, PAGE_SIZE_4K) == STATUS_OUT_OF_MEMORY);

            // Free everything and verify full coalescing.
            for (VOID* Page : Rest) {
                REQUIRE (PA_FREE (&Allocator, &Page, 1, PAGE_SIZE_4K) == STATUS_SUCCESS);
            }

            REQUIRE (PA_FREE (&Allocator, &Multi, Count, PAGE_SIZE_4K) == STATUS_SUCCESS);
            REQUIRE (Allocator.FreePageCount == Total);

            VOID* Big = NULL;
            REQUIRE (PA_ALLOCATE (&Allocator, &Big, 16, PAGE_SIZE_4K) == STATUS_SUCCESS);
            REQUIRE (PA_FREE (&Allocator, &Big, 16, PAGE_SIZE_4K) == STATUS_SUCCESS);
        }
    }
}

TEST_CASE ("BuddyAllocator 2M page alignment and coalescing", "[BuddyAllocator]") {
    BUDDY_ALLOCATOR Allocator { };

    SECTION ("Allocates, splits, and re-coalesces 2M pages") {
        AlignedBuffer Buf (PAGE_SIZE_2M, PAGE_SIZE_2M * 2); // 4 MiB, 2M-aligned

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr, Buf.Size) == STATUS_SUCCESS);

        VOID* Page2M = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &Page2M, 1, PAGE_SIZE_2M) == STATUS_SUCCESS);
        REQUIRE (Page2M != NULL);
        REQUIRE (IS_ALIGNED ((UINTN)Page2M, PAGE_SIZE_2M));

        REQUIRE (PA_FREE (&Allocator, &Page2M, 1, PAGE_SIZE_2M) == STATUS_SUCCESS);
        REQUIRE (Page2M == NULL);

        // Split all 512 pages of the 2M block into 4K pages, then free them all.
        std::vector<VOID*> Small;

        Small.reserve (512);
        for (UINTN i = 0; i < 512; i++) {
            VOID* Page4K = NULL;
            REQUIRE (PA_ALLOCATE (&Allocator, &Page4K, 1, PAGE_SIZE_4K) == STATUS_SUCCESS);
            Small.push_back (Page4K);
        }

        // Now no 2M block should be available.
        VOID* ShouldFail = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &ShouldFail, 1, PAGE_SIZE_2M) == STATUS_OUT_OF_MEMORY);

        for (VOID* Page4K : Small) {
            REQUIRE (PA_FREE (&Allocator, &Page4K, 1, PAGE_SIZE_4K) == STATUS_SUCCESS);
        }

        // Verify coalescing restored the full 2M block.
        Page2M = NULL;
        REQUIRE (PA_ALLOCATE (&Allocator, &Page2M, 1, PAGE_SIZE_2M) == STATUS_SUCCESS);
        REQUIRE (IS_ALIGNED ((UINTN)Page2M, PAGE_SIZE_2M));
        REQUIRE (PA_FREE (&Allocator, &Page2M, 1, PAGE_SIZE_2M) == STATUS_SUCCESS);
    }

    SECTION ("Returns 2M-aligned address even when region start is only 4K-aligned") {
        AlignedBuffer Buf (PAGE_SIZE_2M, PAGE_SIZE_2M * 3);
        UINTN         UnalignedStart = (UINTN)Buf.Ptr + PAGE_SIZE_4K;
        UINTN         UnalignedLen   = (PAGE_SIZE_2M * 3) - PAGE_SIZE_4K;

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, UnalignedStart, UnalignedLen) == STATUS_SUCCESS);

        VOID* Page2M = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &Page2M, 1, PAGE_SIZE_2M) == STATUS_SUCCESS);
        REQUIRE (IS_ALIGNED ((UINTN)Page2M, PAGE_SIZE_2M));
        REQUIRE ((UINTN)Page2M == (UINTN)Buf.Ptr + PAGE_SIZE_2M);

        REQUIRE (PA_FREE (&Allocator, &Page2M, 1, PAGE_SIZE_2M) == STATUS_SUCCESS);
    }
}

TEST_CASE ("BuddyAllocator region isolation and error handling", "[BuddyAllocator]") {
    BUDDY_ALLOCATOR Allocator { };

    SECTION ("Isolates adjacent regions without cross-region coalescing") {
        AlignedBuffer Buf (PAGE_SIZE_4K * 16, PAGE_SIZE_4K * 16);

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr, PAGE_SIZE_4K * 8) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr + (PAGE_SIZE_4K * 8), PAGE_SIZE_4K * 8) == STATUS_SUCCESS);

        REQUIRE (Allocator.RegionCount == 2);
        REQUIRE (Allocator.TotalPages == 14); // 7 + 7

        VOID* CannotSpan = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &CannotSpan, 8, PAGE_SIZE_4K) == STATUS_OUT_OF_MEMORY);

        VOID* FourA = NULL;
        VOID* FourB = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &FourA, 4, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (PA_ALLOCATE (&Allocator, &FourB, 4, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (PA_FREE (&Allocator, &FourA, 4, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (PA_FREE (&Allocator, &FourB, 4, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (Allocator.FreePageCount == 14);
    }

    SECTION ("Rejects invalid parameters, overflow, and double-free") {
        AlignedBuffer Buf (PAGE_SIZE_4K * 16, PAGE_SIZE_4K * 16);

        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Buf.Ptr, Buf.Size) == STATUS_SUCCESS);

        VOID* Addr = NULL;

        REQUIRE (Allocator.AllocatePages (NULL, &Addr, 1, PAGE_SIZE_4K) == STATUS_NOT_INITIALIZED);
        REQUIRE (PA_ALLOCATE (&Allocator, NULL, 1, PAGE_SIZE_4K) == STATUS_INVALID_PARAMETER);
        REQUIRE (PA_ALLOCATE (&Allocator, &Addr, 0, PAGE_SIZE_4K) == STATUS_INVALID_PARAMETER);
        REQUIRE (PA_ALLOCATE (&Allocator, &Addr, 1, 1025) == STATUS_INVALID_ALIGNMENT);
        REQUIRE (PA_ALLOCATE (&Allocator, &Addr, (UINTN_MAX / PAGE_SIZE_4K) + 1, PAGE_SIZE_4K) == STATUS_OUT_OF_MEMORY);
        REQUIRE (PA_ALLOCATE (&Allocator, &Addr, ((UINTN)1 << BUDDY_MAX_ORDER) + 1, PAGE_SIZE_4K) == STATUS_OUT_OF_MEMORY);

        REQUIRE (Allocator.FreePages (NULL, &Addr, 1, PAGE_SIZE_4K) == STATUS_NOT_INITIALIZED);
        REQUIRE (PA_FREE (&Allocator, NULL, 1, PAGE_SIZE_4K) == STATUS_INVALID_PARAMETER);
        REQUIRE (PA_FREE (&Allocator, &Addr, 0, PAGE_SIZE_4K) == STATUS_INVALID_PARAMETER);
        REQUIRE (PA_FREE (&Allocator, &Addr, 1, 1025) == STATUS_INVALID_ALIGNMENT);
        REQUIRE (PA_FREE (&Allocator, &Addr, 1, PAGE_SIZE_4K) == STATUS_INVALID_PARAMETER); // *Addr == NULL

        VOID* Misaligned = (VOID*)(Allocator.Regions[0].UsableStart + 16);

        REQUIRE (PA_FREE (&Allocator, &Misaligned, 1, PAGE_SIZE_4K) == STATUS_INVALID_ALIGNMENT);

        VOID* OutOfRegion = (VOID*)((UINTN)Buf.Ptr + Buf.Size);

        REQUIRE (PA_FREE (&Allocator, &OutOfRegion, 1, PAGE_SIZE_4K) == STATUS_INVALID_ADDRESS);

        // Allocate, free, then double-free must fail without changing FreePageCount.
        UINTN InitialFree = Allocator.FreePageCount;
        VOID* Page        = NULL;

        REQUIRE (PA_ALLOCATE (&Allocator, &Page, 2, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (Allocator.FreePageCount == InitialFree - 2);

        VOID* Saved = Page;

        REQUIRE (PA_FREE (&Allocator, &Page, 2, PAGE_SIZE_4K) == STATUS_SUCCESS);
        REQUIRE (Page == NULL);
        REQUIRE (Allocator.FreePageCount == InitialFree);

        REQUIRE (PA_FREE (&Allocator, &Saved, 2, PAGE_SIZE_4K) == STATUS_INVALID_ADDRESS);
        REQUIRE (Saved != NULL);
        REQUIRE (Allocator.FreePageCount == InitialFree);
    }
}

TEST_CASE ("SlabAllocator backed by BuddyAllocator leaks zero pages", "[BuddyAllocator][SlabAllocator]") {
    BUDDY_ALLOCATOR Buddy { };
    AlignedBuffer   Buf (PAGE_SIZE_4K * 64, PAGE_SIZE_4K * 64);

    REQUIRE (RtlBuddyAllocatorInitialize (&Buddy) == STATUS_SUCCESS);
    REQUIRE (RtlBuddyAllocatorAddRegion (&Buddy, (UINTN)Buf.Ptr, Buf.Size) == STATUS_SUCCESS);

    UINTN       InitialFree = Buddy.FreePageCount;

    SLAB_CACHE* Cache = NULL;

    REQUIRE (RtlCreateSlabCache (&Cache, (PAGE_ALLOCATOR*)&Buddy, 64, SLAB_CACHE_FLAGS_ZERO, NULL, NULL) == STATUS_SUCCESS);
    REQUIRE (Buddy.FreePageCount < InitialFree);

    std::vector<VOID*> Objects;

    Objects.reserve (Cache->ObjectCount * 3 + 5);

    for (UINTN i = 0; i < Cache->ObjectCount * 3 + 5; i++) {
        VOID* Obj = NULL;
        REQUIRE (RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, &Obj) == STATUS_SUCCESS);
        REQUIRE (Obj != NULL);

        // Verify SLAB_CACHE_FLAGS_ZERO worked.
        UINT8* Bytes = (UINT8*)Obj;
        for (UINTN j = 0; j < Cache->ObjectSize; j++) {
            REQUIRE (Bytes[j] == 0);
        }

        RtlFillMemory (Obj, Cache->ObjectSize, (UINT8)(i & 0xFF));
        Objects.push_back (Obj);
    }

    // Free in mixed order (evens reverse, then odds forward).
    for (UINTN i = Objects.size (); i > 0; i--) {
        if (((i - 1) % 2) == 0) {
            VOID* Obj = Objects[i - 1];
            REQUIRE (RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &Obj) == STATUS_SUCCESS);
            REQUIRE (Obj == NULL);
        }
    }

    for (UINTN i = 1; i < Objects.size (); i += 2) {
        VOID* Obj = Objects[i];
        REQUIRE (RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &Obj) == STATUS_SUCCESS);
        REQUIRE (Obj == NULL);
    }

    REQUIRE (RtlDestroySlabCache (&Cache) == STATUS_SUCCESS);
    REQUIRE (Cache == NULL);
    REQUIRE (Buddy.FreePageCount == Buddy.TotalPages);
}
