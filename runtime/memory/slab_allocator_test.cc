#include <cstdlib>
#include <vector>

#include "runtime/memory/memory.h"
#include "runtime/memory/slab_allocator.h"

#include <catch2/catch_test_macros.hpp>

//
// Emulation code for page allocator.
//
PAGE_ALLOCATOR g_MallocAllocator = {
    [](PAGE_ALLOCATOR* Self, VOID** Address, UINTN Pages, UINTN Align) -> STATUS {
        if (Align == 0) {
            Align = PAGE_SIZE_4K;
        }

        if ((Address == NULL) || ((Align != PAGE_SIZE_4K) && (Align != PAGE_SIZE_2M) && (Align != PAGE_SIZE_1G))) {
            return STATUS_INVALID_PARAMETER;
        }

        if (Pages < 1) {
            return STATUS_INVALID_PARAMETER;
        }

        *Address = malloc (Pages * Align);
        if (*Address == NULL) {
            return STATUS_OUT_OF_MEMORY;
        }

        return STATUS_SUCCESS;
    },
    [](PAGE_ALLOCATOR* Self, VOID** Address, UINTN Pages, UINTN Align) -> STATUS {
        if ((Address == NULL) || (Pages == 0) || ((Align != PAGE_SIZE_4K) && (Align != PAGE_SIZE_2M) && (Align != PAGE_SIZE_1G))) {
            return STATUS_INVALID_PARAMETER;
        }

        if (Pages < 1) {
            return STATUS_INVALID_PARAMETER;
        }

        free (*Address);

        return STATUS_SUCCESS;
    }
};

//
// Emulation code for a full page allocator.
//
PAGE_ALLOCATOR g_NullAllocator = {
    [](PAGE_ALLOCATOR* Self, VOID** Address, UINTN Pages, UINTN Align) -> STATUS {
        return STATUS_OUT_OF_MEMORY;
    },
    [](PAGE_ALLOCATOR* Self, VOID** Address, UINTN Pages, UINTN Align) -> STATUS {
        return STATUS_SUCCESS;
    }
};

TEST_CASE ("RtlCreateSlabCache", "[SlabAllocator]") {
    SLAB_CACHE* Cache  = NULL;
    STATUS      Status = STATUS_SUCCESS;

    SECTION ("Check for invalid parameter") {
        Status = RtlCreateSlabCache (NULL, &g_MallocAllocator, sizeof (UINTN), SLAB_CACHE_FLAGS_NONE, NULL, NULL);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);

        Status = RtlCreateSlabCache (&Cache, NULL, sizeof (UINTN), SLAB_CACHE_FLAGS_NONE, NULL, NULL);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);

        Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, 0, SLAB_CACHE_FLAGS_NONE, NULL, NULL);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);

        Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, sizeof (UINTN), SLAB_CACHE_FLAGS_NONE, NULL, NULL);
        REQUIRE (Status == STATUS_SUCCESS);

        Status = RtlDestroySlabCache (&Cache);
        REQUIRE (Status == STATUS_SUCCESS);
    }

    SECTION ("Create and destroy a slab cache") {
        Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, sizeof (UINTN), SLAB_CACHE_FLAGS_NONE, NULL, NULL);

        REQUIRE (Status == STATUS_SUCCESS);

        REQUIRE (Cache != NULL);
        REQUIRE (Cache->BaseAllocator == &g_MallocAllocator);
        REQUIRE (Cache->ObjectSize == sizeof (UINTN));
        REQUIRE (Cache->ObjectCount == ALIGN_UP (PAGE_SIZE_4K, sizeof (UINTN)) / sizeof (UINTN));
        REQUIRE (Cache->Flags == SLAB_CACHE_FLAGS_NONE);
        REQUIRE (Cache->Ctor == RtlDefaultSlabCtor);
        REQUIRE (Cache->Dtor == RtlDefaultSlabDtor);
        REQUIRE (Cache->Empty == NULL);
        REQUIRE (Cache->Partial == NULL);
        REQUIRE (Cache->Full == NULL);

        Status = RtlDestroySlabCache (&Cache);
        REQUIRE (Status == STATUS_SUCCESS);
    }

    SECTION ("Make sure we cannot allocate a cache if the base allocator is full") {
        Status = RtlCreateSlabCache (&Cache, &g_NullAllocator, sizeof (UINTN), SLAB_CACHE_FLAGS_NONE, NULL, NULL);
        REQUIRE (Status == STATUS_OUT_OF_MEMORY);
    }
}

TEST_CASE ("RtlDestroySlabCache", "[SlabAllocator]") {
    SLAB_CACHE* Cache  = NULL;
    STATUS      Status = STATUS_SUCCESS;

    SECTION ("Invalid arguments") {
        Status = RtlDestroySlabCache (NULL);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);

        Status = RtlDestroySlabCache (&Cache);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);
    }
}

TEST_CASE ("RtlSlabAllocate", "[SlabAllocator]") {
    SLAB_CACHE* Cache  = NULL;
    STATUS      Status = STATUS_SUCCESS;

    Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, sizeof (UINTN), SLAB_CACHE_FLAGS_NONE, NULL, NULL);
    REQUIRE (Status == STATUS_SUCCESS);

    SECTION ("Allocate a single object") {
        UINTN* Object = NULL;

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
        REQUIRE (Status == STATUS_SUCCESS);

        // We need an object
        REQUIRE (Object != NULL);

        // Make sure we correctly moved the object from the empty list to the partial list
        REQUIRE (Cache->Empty == NULL);
        REQUIRE (Cache->Partial != NULL);
        REQUIRE (Cache->Partial->FreeCount == Cache->ObjectCount - 1);
        REQUIRE (Cache->Partial->Next == NULL);

        // And it shouldn't be in the full list
        REQUIRE (Cache->Full == NULL);
    }

    SECTION ("Allocate all Objects") {
        UINTN* Object = NULL;

        for (UINTN i = 0; i < Cache->ObjectCount; i++) {
            Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
            REQUIRE (Status == STATUS_SUCCESS);

            // We need an object
            REQUIRE (Object != NULL);
            REQUIRE (Cache->Empty == NULL);

            if (i <= Cache->ObjectCount - 2) {
                REQUIRE (Cache->Partial != NULL);
                REQUIRE (Cache->Partial->FreeCount == Cache->ObjectCount - i - 1);
                REQUIRE (Cache->Partial->Next == NULL);
            }
        }

        // We should have allocated all objects
        REQUIRE (Cache->Full != NULL);
    }

    SECTION ("Don't allocate at all") {
        // Just to test the teardown code
    }

    SECTION ("Allocate invalid arguments") {
        UINTN* Object = NULL;

        Status = RtlSlabAllocate (NULL, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, NULL);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
        REQUIRE (Status == STATUS_SUCCESS);

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
        REQUIRE (Status == STATUS_SUCCESS);
    }

    SECTION ("Over-allocate") {
        UINTN* Object = NULL;

        for (UINTN i = 0; i < Cache->ObjectCount; i++) {
            Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
            REQUIRE (Status == STATUS_SUCCESS);
        }

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
        REQUIRE (Status == STATUS_SUCCESS); // This should be a new slab
        REQUIRE (Cache->Full != NULL);
        REQUIRE (Cache->Full->Next == NULL);
        REQUIRE (Cache->Full->FreeCount == 0);

        REQUIRE (Cache->Partial != NULL);
        REQUIRE (Cache->Partial->Next == NULL);
        REQUIRE (Cache->Partial->FreeCount == Cache->ObjectCount - 1);
    }

    SECTION ("Allocate and free") {
        UINTN* Object = NULL;

        // Allocate
        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
        REQUIRE (Status == STATUS_SUCCESS); // This should be a new slab
        REQUIRE (Cache->Partial != NULL);
        REQUIRE (Cache->Partial->Next == NULL);
        REQUIRE (Cache->Partial->FreeCount == Cache->ObjectCount - 1);

        // Free
        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
        REQUIRE (Status == STATUS_SUCCESS);
        REQUIRE (Object == NULL);
        REQUIRE (Cache->Empty != NULL);
        REQUIRE (Cache->Empty->Next == NULL);
        REQUIRE (Cache->Empty->FreeCount == Cache->ObjectCount);
        REQUIRE (Cache->Partial == NULL);
    }

    SECTION ("Free with invalid arguments") {
        UINTN* Object = NULL;

        Status = RtlSlabFree (NULL, SLAB_CACHE_FLAGS_NONE, (VOID**)&Object);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);

        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, NULL);
        REQUIRE (Status == STATUS_INVALID_PARAMETER);
    }

    //
    // Teardown
    //
    Status = RtlDestroySlabCache (&Cache);
    REQUIRE (Status == STATUS_SUCCESS);
}

TEST_CASE ("SlabAllocator regression tests", "[SlabAllocator]") {
    SECTION ("3-slab Full and Partial list manipulation does not corrupt links") {
        SLAB_CACHE*        Cache  = NULL;
        STATUS             Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, 64, SLAB_CACHE_FLAGS_NONE, NULL, NULL);

        REQUIRE (Status == STATUS_SUCCESS);

        std::vector<VOID*> Objects;

        Objects.reserve (Cache->ObjectCount * 3);

        // Fill 3 slabs completely.
        for (UINTN i = 0; i < Cache->ObjectCount * 3; i++) {
            VOID* Obj = NULL;
            Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, &Obj);
            REQUIRE (Status == STATUS_SUCCESS);
            Objects.push_back (Obj);
        }

        REQUIRE (Cache->Full != NULL);
        REQUIRE (Cache->Full->Next != NULL);
        REQUIRE (Cache->Full->Next->Next != NULL);
        REQUIRE (Cache->Full->Next->Next->Next == NULL);

        // Free one object from the middle slab (slab 1) and then one from the tail slab (slab 0).
        // Under the old MoveSlabToList bug, removing the middle slab corrupted the tail slab's Prev pointer.
        VOID* MiddleObj = Objects[Cache->ObjectCount];
        VOID* TailObj   = Objects[0];
        VOID* HeadObj   = Objects[Cache->ObjectCount * 2];

        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &MiddleObj);
        REQUIRE (Status == STATUS_SUCCESS);
        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &TailObj);
        REQUIRE (Status == STATUS_SUCCESS);

        // Verify list traversal terminates and lookup of an unknown pointer returns STATUS_NOT_FOUND.
        VOID*  Unknown = (VOID*)0x12345678;
        STATUS Lookup  = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &Unknown);

        REQUIRE (Lookup == STATUS_NOT_FOUND);

        // Move the remaining head slab to Partial so all 3 slabs are in Partial.
        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &HeadObj);
        REQUIRE (Status == STATUS_SUCCESS);

        REQUIRE (Cache->Full == NULL);
        REQUIRE (Cache->Partial != NULL);
        REQUIRE (Cache->Partial->Next != NULL);
        REQUIRE (Cache->Partial->Next->Next != NULL);
        REQUIRE (Cache->Partial->Next->Next->Next == NULL);

        // Free another object from the middle and tail Partial slabs and re-check link integrity.
        VOID* MiddleObj2 = Objects[Cache->ObjectCount + 1];
        VOID* TailObj2   = Objects[1];

        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &MiddleObj2);
        REQUIRE (Status == STATUS_SUCCESS);
        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &TailObj2);
        REQUIRE (Status == STATUS_SUCCESS);

        Unknown = (VOID*)0x12345678;
        Lookup  = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &Unknown);
        REQUIRE (Lookup == STATUS_NOT_FOUND);

        Status = RtlDestroySlabCache (&Cache);
        REQUIRE (Status == STATUS_SUCCESS);
        REQUIRE (Cache == NULL);
    }

    SECTION ("SLAB_CACHE_FLAGS_ZERO zeroes objects on allocate and free") {
        PAGE_ALLOCATOR DirtyAllocator = {
            [](PAGE_ALLOCATOR* Self,     VOID** Address, UINTN Pages, UINTN Align) -> STATUS {
                UNUSED (Self);
                *Address = std::malloc (Pages * Align);
                if (*Address == NULL) {
                    return STATUS_OUT_OF_MEMORY;
                }

                RtlFillMemory (*Address, Pages * Align,  0xA5);
                return STATUS_SUCCESS;
            },
            [](PAGE_ALLOCATOR* Self,     VOID** Address, UINTN Pages, UINTN Align) -> STATUS {
                UNUSED (Self);
                UNUSED (Pages);
                UNUSED (Align);
                std::free (*Address);
                *Address = NULL;
                return STATUS_SUCCESS;
            }
        };

        SLAB_CACHE*    Cache  = NULL;
        STATUS         Status = RtlCreateSlabCache (&Cache, &DirtyAllocator, 32, SLAB_CACHE_FLAGS_ZERO, NULL, NULL);

        REQUIRE (Status == STATUS_SUCCESS);

        UINT8*         Obj = NULL;

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Obj);
        REQUIRE (Status == STATUS_SUCCESS);

        for (UINTN i = 0; i < Cache->ObjectSize; i++) {
            REQUIRE (Obj[i] == 0);
        }

        // Dirty the object, free it with NONE flags, and re-allocate.
        RtlFillMemory (Obj, Cache->ObjectSize, 0x5A);
        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Obj);
        REQUIRE (Status == STATUS_SUCCESS);

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, (VOID**)&Obj);
        REQUIRE (Status == STATUS_SUCCESS);

        for (UINTN i = 0; i < Cache->ObjectSize; i++) {
            REQUIRE (Obj[i] == 0);
        }

        Status = RtlDestroySlabCache (&Cache);
        REQUIRE (Status == STATUS_SUCCESS);
    }

    SECTION ("Ctor and Dtor failure propagation and rollback") {
        auto FailCtor = [](VOID* Object, SLAB_CACHE* Cache, UINTN Flags) -> STATUS {
                            UNUSED (Object);
                            UNUSED (Cache);
                            UNUSED (Flags);
                            return STATUS_FAILURE;
                        };
        auto FailDtor = [](VOID* Object, SLAB_CACHE* Cache, UINTN Flags) -> STATUS {
                            UNUSED (Object);
                            UNUSED (Cache);
                            UNUSED (Flags);
                            return STATUS_FAILURE;
                        };

        SLAB_CACHE* Cache  = NULL;
        STATUS      Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, 32, SLAB_CACHE_FLAGS_NONE, FailCtor, NULL);

        REQUIRE (Status == STATUS_SUCCESS);

        VOID*       Obj = (VOID*)0xDEADBEEF;

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, &Obj);
        REQUIRE (Status == STATUS_FAILURE);
        REQUIRE (Obj == NULL);
        REQUIRE (Cache->Empty != NULL);
        REQUIRE (Cache->Empty->FreeCount == Cache->ObjectCount);

        Status = RtlDestroySlabCache (&Cache);
        REQUIRE (Status == STATUS_SUCCESS);

        Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, 32, SLAB_CACHE_FLAGS_NONE, NULL, FailDtor);
        REQUIRE (Status == STATUS_SUCCESS);

        Obj    = NULL;
        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, &Obj);
        REQUIRE (Status == STATUS_SUCCESS);

        VOID*  SavedObj = Obj;
        STATUS FreeSt   = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &Obj);

        REQUIRE (FreeSt == STATUS_FAILURE);
        REQUIRE (Obj == SavedObj);
        REQUIRE (Cache->Partial != NULL);
        REQUIRE (Cache->Partial->FreeCount == Cache->ObjectCount - 1);

        // Allow teardown to succeed by restoring the default destructor.
        Cache->Dtor = RtlDefaultSlabDtor;
        Status      = RtlDestroySlabCache (&Cache);
        REQUIRE (Status == STATUS_SUCCESS);
    }

    SECTION ("Non-power-of-2 ObjectSize aligns objects and handles multiple slabs") {
        const UINTN Sizes[] = { 13, 24, 300, 3000 };

        for (UINTN Size : Sizes) {
            SLAB_CACHE* Cache  = NULL;
            STATUS      Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, Size, SLAB_CACHE_FLAGS_NONE, NULL, NULL);
            REQUIRE (Status == STATUS_SUCCESS);
            REQUIRE (IS_ALIGNED (Cache->ObjectSize, sizeof (VOID*)));
            REQUIRE (Cache->ObjectSize >= Size);

            std::vector<VOID*> Objects;
            for (UINTN i = 0; i < Cache->ObjectCount + 3; i++) {
                VOID* Obj = NULL;
                Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, &Obj);
                REQUIRE (Status == STATUS_SUCCESS);
                REQUIRE (IS_ALIGNED ((UINTN)Obj, sizeof (VOID*)));
                Objects.push_back (Obj);
            }

            for (VOID* Obj : Objects) {
                Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &Obj);
                REQUIRE (Status == STATUS_SUCCESS);
            }

            Status = RtlDestroySlabCache (&Cache);
            REQUIRE (Status == STATUS_SUCCESS);
        }
    }

    SECTION ("Rejects interior misaligned pointers and trailing page padding") {
        // ObjectSize 3000 -> ObjectCount 16 -> 48000 bytes active, rounded to 12 pages (49152 bytes).
        SLAB_CACHE* Cache  = NULL;
        STATUS      Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, 3000, SLAB_CACHE_FLAGS_NONE, NULL, NULL);

        REQUIRE (Status == STATUS_SUCCESS);

        VOID*       Obj = NULL;

        Status = RtlSlabAllocate (Cache, SLAB_CACHE_FLAGS_NONE, &Obj);
        REQUIRE (Status == STATUS_SUCCESS);

        VOID* Interior = (VOID*)((UINT8*)Obj + 1);

        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &Interior);
        REQUIRE (Status == STATUS_INVALID_ALIGNMENT);

        UINTN ActiveEnd = (UINTN)Cache->Partial->Data + (Cache->ObjectCount * Cache->ObjectSize);

        REQUIRE (ActiveEnd < (UINTN)Cache->Partial->DataEnd);

        VOID* PaddingPtr = (VOID*)ActiveEnd;

        Status = RtlSlabFree (Cache, SLAB_CACHE_FLAGS_NONE, &PaddingPtr);
        REQUIRE (Status == STATUS_NOT_FOUND);
        REQUIRE (Cache->Partial->FreeCount == Cache->ObjectCount - 1);

        Status = RtlDestroySlabCache (&Cache);
        REQUIRE (Status == STATUS_SUCCESS);
    }

    SECTION ("Rejects huge ObjectSize that would overflow slab size calculation") {
        SLAB_CACHE* Cache  = NULL;
        STATUS      Status = RtlCreateSlabCache (&Cache, &g_MallocAllocator, UINTN_MAX / 2, SLAB_CACHE_FLAGS_NONE, NULL, NULL);

        REQUIRE (Status == STATUS_INVALID_PARAMETER);
        REQUIRE (Cache == NULL);
    }
}
