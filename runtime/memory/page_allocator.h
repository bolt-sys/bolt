/**
 * @file page_allocator.h
 * @brief Generic page allocator interface and page-size constants.
 */
#pragma once

#include "runtime/status.h"
#include "runtime/types.h"

EXTERN_C_START

typedef struct _PAGE_ALLOCATOR PAGE_ALLOCATOR;

/**
 * @brief Allocate a range of pages
 *
 * @param[in]  Self    The allocator to use
 * @param[out] Address The address of the allocated memory
 * @param[in]  Pages   The amount of pages to allocate
 * @param[in]  Align   The alignment of the allocation
 *                     must be (PAGE_SIZE_4K, PAGE_SIZE_2M, PAGE_SIZE_1G)
 *
 * @return STATUS_SUCCESS             The allocation was successful
 * @return STATUS_INVALID_PARAMETER   Address is NULL or Pages is 0
 * @return STATUS_INVALID_ALIGNMENT   Align is not a valid page size
 * @return STATUS_OUT_OF_MEMORY       The allocation failed
 * @return STATUS_NOT_INITIALIZED     The Allocator is not initialized
 **/
typedef
STATUS
(SYSAPI_ABI * PA_ALLOCATE_PAGES)(
    IN PAGE_ALLOCATOR* Self,
    OUT VOID**         Address,
    IN  UINTN          Pages,
    IN  UINTN          Align
    );

/**
 * @brief Free a range of pages
 *
 * after the page has been freed, *Address will be set to NULL.
 *
 * @param[in]     Self    The allocator to use
 * @param[in,out] Address The address of the allocated memory
 * @param[in]     Pages   The amount of pages to free
 * @param[in]     Align   The alignment of the allocation
 *                        must be (PAGE_SIZE_4K, PAGE_SIZE_2M, PAGE_SIZE_1G)
 *
 * @return STATUS_SUCCESS              The free was successful
 * @return STATUS_INVALID_PARAMETER    Address is NULL or Pages is 0
 * @return STATUS_INVALID_ALIGNMENT    The address is not page aligned
 * @return STATUS_NOT_IMPLEMENTED      The function is not implemented
 * @return STATUS_NOT_INITIALIZED      The Allocator is not initialized
 *
 * @note This function will not check for the validity of the address
 *       or the amount of pages to free. It is up to the caller to
 *       ensure that the address and the amount of pages are correct.
 **/
typedef
STATUS
(SYSAPI_ABI * PA_FREE_PAGES)(
    IN     PAGE_ALLOCATOR* Self,
    IN OUT VOID**          Address,
    IN     UINTN           Pages,
    IN     UINTN           Align
    );

// A simple allocators struct must look like this:
//
// typedef struct _MY_PAGE_ALLOCATOR {
//      PA_ALLOCATE_PAGES AllocatePages;
//      PA_FREE_PAGES FreePages;
//
//      ... implementation specific ...
// } MY_ALLOCATOR;
//
typedef struct _PAGE_ALLOCATOR {
    PA_ALLOCATE_PAGES AllocatePages;
    PA_FREE_PAGES     FreePages;
} PAGE_ALLOCATOR;

STATIC INLINE STATUS
PaAllocatePages (
    IN  PAGE_ALLOCATOR* Allocator,
    OUT VOID**          Address,
    IN  UINTN           Pages,
    IN  UINTN           Align
    )
{
    if ((Allocator == NULL) || (Allocator->AllocatePages == NULL)) {
        return STATUS_NOT_INITIALIZED;
    }

    return Allocator->AllocatePages (Allocator, Address, Pages, Align);
}

STATIC INLINE STATUS
PaFreePages (
    IN     PAGE_ALLOCATOR* Allocator,
    IN OUT VOID**          Address,
    IN     UINTN           Pages,
    IN     UINTN           Align
    )
{
    if ((Allocator == NULL) || (Allocator->FreePages == NULL)) {
        return STATUS_NOT_INITIALIZED;
    }

    return Allocator->FreePages (Allocator, Address, Pages, Align);
}

/**
 * @brief Allocates pages using the given page allocator.
 */
#define PA_ALLOCATE(_Allocator, _Address, _Pages, _Align) \
    PaAllocatePages ((PAGE_ALLOCATOR*)(_Allocator), (_Address), (_Pages), (_Align))

/**
 * @brief Frees pages using the given page allocator.
 */
#define PA_FREE(_Allocator, _Address, _Pages, _Align) \
    PaFreePages ((PAGE_ALLOCATOR*)(_Allocator), (_Address), (_Pages), (_Align))

#define PAGE_SIZE_4K 0x1000
#define PAGE_SIZE_2M 0x200000
#define PAGE_SIZE_1G 0x40000000

EXTERN_C_END
