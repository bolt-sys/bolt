#include <cstdlib>

#include "runtime/memory/buddy_allocator.h"
#include "runtime/memory/virtual_allocator.h"

#include <catch2/catch_test_macros.hpp>

namespace {
struct TestBuddy {
    VOID*           Raw;
    BUDDY_ALLOCATOR Allocator;

    explicit TestBuddy (
                        UINTN Pages = 64
                        )
        : Raw (std::aligned_alloc ((Pages >= 16) ? (PAGE_SIZE_4K * 16) : PAGE_SIZE_4K, PAGE_SIZE_4K * Pages)),
        Allocator {}
    {
        REQUIRE (Raw != NULL);
        REQUIRE (RtlBuddyAllocatorInitialize (&Allocator) == STATUS_SUCCESS);
        REQUIRE (RtlBuddyAllocatorAddRegion (&Allocator, (UINTN)Raw, PAGE_SIZE_4K * Pages) == STATUS_SUCCESS);
    }

    ~TestBuddy (
                )
    {
        std::free (Raw);
    }

    PAGE_ALLOCATOR*
    Base (
        )
    {
        return (PAGE_ALLOCATOR*)&Allocator;
    }

    TestBuddy (
               const TestBuddy &
               ) = delete;
    TestBuddy &
    operator= (
        const TestBuddy &
        ) = delete;
};

constexpr UINTN kRangeStart = 0xFFFF900000000000ULL;
constexpr UINTN kRangeEnd   = 0xFFFF900010000000ULL; // 256 MiB
} // namespace

TEST_CASE ("RtlVirtualAllocatorInitialize and Destroy", "[VirtualAllocator]") {
    TestBuddy         Buddy;
    VIRTUAL_ALLOCATOR Alloc { };

    SECTION ("Rejects invalid parameters and uninitialized destroy") {
        REQUIRE (RtlVirtualAllocatorInitialize (NULL, Buddy.Base (), kRangeStart, kRangeEnd) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, NULL, kRangeStart, kRangeEnd) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, Buddy.Base (), kRangeEnd, kRangeStart) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, Buddy.Base (), kRangeStart, kRangeStart) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, Buddy.Base (), kRangeStart + 1, kRangeEnd) == STATUS_INVALID_ALIGNMENT);
        REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, Buddy.Base (), kRangeStart, kRangeEnd + 1) == STATUS_INVALID_ALIGNMENT);

        REQUIRE (RtlVirtualAllocatorDestroy (NULL) == STATUS_INVALID_PARAMETER);
        REQUIRE (RtlVirtualAllocatorDestroy (&Alloc) == STATUS_NOT_INITIALIZED);
    }

    SECTION ("Clean destroy returns all backing buddy pages") {
        REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, Buddy.Base (), kRangeStart, kRangeEnd) == STATUS_SUCCESS);
        REQUIRE (RtlVirtualAllocatorDestroy (&Alloc) == STATUS_SUCCESS);
        REQUIRE (Alloc.NodeCache == NULL);
        REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
    }
}

TEST_CASE ("RtlVirtualReserve sequential, alignment, and gap reuse", "[VirtualAllocator]") {
    TestBuddy         Buddy;
    VIRTUAL_ALLOCATOR Alloc { };

    REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, Buddy.Base (), kRangeStart, kRangeEnd) == STATUS_SUCCESS);

    SECTION ("Sequential reservations round up to 4K and stay sorted") {
        UINTN A = 0;
        UINTN B = 0;
        UINTN C = 0;

        REQUIRE (RtlVirtualReserve (&Alloc, 1, 0, VM_FLAG_READ | VM_FLAG_WRITE, VM_REGION_RAM, &A) == STATUS_SUCCESS);
        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K + 1, 0, VM_FLAG_READ, VM_REGION_RAM, &B) == STATUS_SUCCESS);
        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K * 3, 0, VM_FLAG_READ | VM_FLAG_EXECUTE, VM_REGION_RESERVED, &C) == STATUS_SUCCESS);

        REQUIRE (A == kRangeStart);
        REQUIRE (B == kRangeStart + PAGE_SIZE_4K);
        REQUIRE (C == kRangeStart + (PAGE_SIZE_4K * 3));
        REQUIRE (Alloc.RegionCount == 3);
        REQUIRE (Alloc.ReservedBytes == PAGE_SIZE_4K * 6);

        // Verify doubly-linked list order.
        REQUIRE (Alloc.Head->Base == A);
        REQUIRE (Alloc.Head->Next->Base == B);
        REQUIRE (Alloc.Tail->Base == C);
        REQUIRE (Alloc.Tail->Prev->Base == B);

        // Release middle region B and verify gap reuse.
        UINTN          ReleasedSize = 0;
        VM_REGION_TYPE ReleasedType = VM_REGION_RESERVED;

        REQUIRE (RtlVirtualRelease (&Alloc, B, &ReleasedSize, &ReleasedType) == STATUS_SUCCESS);
        REQUIRE (ReleasedSize == PAGE_SIZE_4K * 2);
        REQUIRE (ReleasedType == VM_REGION_RAM);
        REQUIRE (Alloc.RegionCount == 2);
        REQUIRE (Alloc.ReservedBytes == PAGE_SIZE_4K * 4);

        // Fits in B's 2-page gap.
        UINTN D = 0;

        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K, 0, VM_FLAG_READ | VM_FLAG_WRITE, VM_REGION_RAM, &D) == STATUS_SUCCESS);
        REQUIRE (D == B);

        // Too large for remaining 1-page gap after D -> placed after C.
        UINTN E = 0;

        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K * 2, 0, VM_FLAG_READ | VM_FLAG_WRITE, VM_REGION_RAM, &E) == STATUS_SUCCESS);
        REQUIRE (E == C + (PAGE_SIZE_4K * 3));

        // Release head, tail, middle, and sole element.
        REQUIRE (RtlVirtualRelease (&Alloc, A, NULL, NULL) == STATUS_SUCCESS);
        REQUIRE (RtlVirtualRelease (&Alloc, E, NULL, NULL) == STATUS_SUCCESS);
        REQUIRE (RtlVirtualRelease (&Alloc, C, NULL, NULL) == STATUS_SUCCESS);
        REQUIRE (RtlVirtualRelease (&Alloc, D, NULL, NULL) == STATUS_SUCCESS);
        REQUIRE (Alloc.RegionCount == 0);
        REQUIRE (Alloc.ReservedBytes == 0);
        REQUIRE (Alloc.Head == NULL);
        REQUIRE (Alloc.Tail == NULL);

        // Unknown / double release.
        REQUIRE (RtlVirtualRelease (&Alloc, D, NULL, NULL) == STATUS_NOT_FOUND);
    }

    SECTION ("Custom alignment and invalid alignment rejection") {
        UINTN First    = 0;
        UINTN Align64K = 0;
        UINTN Align2M  = 0;

        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K, PAGE_SIZE_4K - 1, VM_FLAG_READ, VM_REGION_RAM, &First) == STATUS_INVALID_ALIGNMENT);
        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K, PAGE_SIZE_4K + 1, VM_FLAG_READ, VM_REGION_RAM, &First) == STATUS_INVALID_ALIGNMENT);
        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K, 6 * PAGE_SIZE_4K, VM_FLAG_READ, VM_REGION_RAM, &First) == STATUS_INVALID_ALIGNMENT);

        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K, PAGE_SIZE_4K, VM_FLAG_READ, VM_REGION_RAM, &First) == STATUS_SUCCESS);
        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K, 0x10000, VM_FLAG_READ, VM_REGION_RAM, &Align64K) == STATUS_SUCCESS);
        REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K, PAGE_SIZE_2M, VM_FLAG_READ, VM_REGION_MMIO, &Align2M) == STATUS_SUCCESS);

        REQUIRE (IS_ALIGNED (Align64K, 0x10000));
        REQUIRE (Align64K == kRangeStart + 0x10000);
        REQUIRE (IS_ALIGNED (Align2M, PAGE_SIZE_2M));
        REQUIRE (Align2M == kRangeStart + PAGE_SIZE_2M);
    }

    REQUIRE (RtlVirtualAllocatorDestroy (&Alloc) == STATUS_SUCCESS);
    REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
}

TEST_CASE ("RtlVirtualReserveAt, FindRegion, and Protect", "[VirtualAllocator]") {
    TestBuddy         Buddy;
    VIRTUAL_ALLOCATOR Alloc { };

    REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, Buddy.Base (), kRangeStart, kRangeEnd) == STATUS_SUCCESS);

    UINTN             Mid  = kRangeStart + (PAGE_SIZE_4K * 10);
    UINTN             Head = kRangeStart;
    UINTN             Tail = kRangeEnd - (PAGE_SIZE_4K * 4);

    // Insert middle, head, tail.
    REQUIRE (RtlVirtualReserveAt (&Alloc, Mid, PAGE_SIZE_4K * 4, VM_FLAG_READ | VM_FLAG_WRITE, VM_REGION_RAM) == STATUS_SUCCESS);
    REQUIRE (RtlVirtualReserveAt (&Alloc, Head, PAGE_SIZE_4K * 2, VM_FLAG_READ, VM_REGION_RESERVED) == STATUS_SUCCESS);
    REQUIRE (RtlVirtualReserveAt (&Alloc, Tail, PAGE_SIZE_4K * 4, VM_FLAG_READ | VM_FLAG_WRITE, VM_REGION_MMIO) == STATUS_SUCCESS);

    // Overlap, out-of-range, and misaligned rejections.
    REQUIRE (RtlVirtualReserveAt (&Alloc, Mid + PAGE_SIZE_4K, PAGE_SIZE_4K, VM_FLAG_READ, VM_REGION_RAM) == STATUS_ALREADY_EXISTS);
    REQUIRE (RtlVirtualReserveAt (&Alloc, Mid - PAGE_SIZE_4K, PAGE_SIZE_4K * 2, VM_FLAG_READ, VM_REGION_RAM) == STATUS_ALREADY_EXISTS);
    REQUIRE (RtlVirtualReserveAt (&Alloc, kRangeStart - PAGE_SIZE_4K, PAGE_SIZE_4K, VM_FLAG_READ, VM_REGION_RAM) == STATUS_OUT_OF_RANGE);
    REQUIRE (RtlVirtualReserveAt (&Alloc, kRangeEnd - PAGE_SIZE_4K, PAGE_SIZE_4K * 2, VM_FLAG_READ, VM_REGION_RAM) == STATUS_OUT_OF_RANGE);
    REQUIRE (RtlVirtualReserveAt (&Alloc, Mid + 16, PAGE_SIZE_4K, VM_FLAG_READ, VM_REGION_RAM) == STATUS_INVALID_ALIGNMENT);

    // FindRegion checks.
    VIRTUAL_REGION* Region = NULL;

    REQUIRE (RtlVirtualFindRegion (&Alloc, Mid, &Region) == STATUS_SUCCESS);
    REQUIRE (Region->Base == Mid);
    REQUIRE (RtlVirtualFindRegion (&Alloc, Mid + PAGE_SIZE_4K * 2 + 123, &Region) == STATUS_SUCCESS);
    REQUIRE (Region->Base == Mid);
    REQUIRE (RtlVirtualFindRegion (&Alloc, Mid + PAGE_SIZE_4K * 4 - 1, &Region) == STATUS_SUCCESS);
    REQUIRE (Region->Base == Mid);
    REQUIRE (RtlVirtualFindRegion (&Alloc, Mid + PAGE_SIZE_4K * 4, &Region) == STATUS_NOT_FOUND);
    REQUIRE (Region == NULL);

    // Protect checks.
    REQUIRE (RtlVirtualProtect (&Alloc, Mid, PAGE_SIZE_4K * 4, VM_FLAG_READ | VM_FLAG_EXECUTE) == STATUS_SUCCESS);
    REQUIRE (RtlVirtualFindRegion (&Alloc, Mid, &Region) == STATUS_SUCCESS);
    REQUIRE (Region->Flags == (VM_FLAG_READ | VM_FLAG_EXECUTE));

    REQUIRE (RtlVirtualProtect (&Alloc, Mid, 0, VM_FLAG_READ) == STATUS_SUCCESS);
    REQUIRE (Region->Flags == VM_FLAG_READ);

    REQUIRE (RtlVirtualProtect (&Alloc, Mid, PAGE_SIZE_4K, VM_FLAG_WRITE) == STATUS_INVALID_PARAMETER);
    REQUIRE (RtlVirtualProtect (&Alloc, Mid + PAGE_SIZE_4K, 0, VM_FLAG_WRITE) == STATUS_NOT_FOUND);

    REQUIRE (RtlVirtualAllocatorDestroy (&Alloc) == STATUS_SUCCESS);
    REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
}

TEST_CASE ("VirtualAllocator overflow protection at top of address space", "[VirtualAllocator]") {
    TestBuddy         Buddy;
    VIRTUAL_ALLOCATOR Alloc { };
    UINTN             TopStart = UINTN_MAX - (PAGE_SIZE_4K * 4) + 1;
    UINTN             TopEnd   = UINTN_MAX - PAGE_SIZE_4K + 1; // 3 pages near top

    REQUIRE (RtlVirtualAllocatorInitialize (&Alloc, Buddy.Base (), TopStart, TopEnd) == STATUS_SUCCESS);

    UINTN             Base = 0;

    REQUIRE (RtlVirtualReserve (&Alloc, UINTN_MAX - 1, 0, VM_FLAG_READ, VM_REGION_RAM, &Base) == STATUS_OUT_OF_MEMORY);
    REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K * 4, 0, VM_FLAG_READ, VM_REGION_RAM, &Base) == STATUS_OUT_OF_MEMORY);
    REQUIRE (RtlVirtualReserveAt (&Alloc, TopStart, UINTN_MAX - 1, VM_FLAG_READ, VM_REGION_RAM) == STATUS_OUT_OF_RANGE);

    REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K * 3, 0, VM_FLAG_READ, VM_REGION_RAM, &Base) == STATUS_SUCCESS);
    REQUIRE (Base == TopStart);
    REQUIRE (RtlVirtualReserve (&Alloc, PAGE_SIZE_4K, 0, VM_FLAG_READ, VM_REGION_RAM, &Base) == STATUS_OUT_OF_MEMORY);

    REQUIRE (RtlVirtualAllocatorDestroy (&Alloc) == STATUS_SUCCESS);
    REQUIRE (Buddy.Allocator.FreePageCount == Buddy.Allocator.TotalPages);
}
