/**
 * @file mem.c
 * @brief Freestanding memory intrinsics required by compiler-generated code in UEFI.
 */
#include "runtime/types.h"

VOID*
memcpy (
    OUT VOID*       Dst,
    IN  CONST VOID* Src,
    IN  UINTN       Len
    )
{
    UINT8*       D = (UINT8*)Dst;
    CONST UINT8* S = (CONST UINT8*)Src;

    for (UINTN i = 0; i < Len; i++) {
        D[i] = S[i];
    }

    return Dst;
}

VOID*
memmove (
    OUT VOID*       Dst,
    IN  CONST VOID* Src,
    IN  UINTN       Len
    )
{
    UINT8*       D = (UINT8*)Dst;
    CONST UINT8* S = (CONST UINT8*)Src;

    if (D < S) {
        for (UINTN i = 0; i < Len; i++) {
            D[i] = S[i];
        }
    } else if (D > S) {
        for (UINTN i = Len; i > 0; i--) {
            D[i - 1] = S[i - 1];
        }
    }

    return Dst;
}

VOID*
memset (
    OUT VOID* Dst,
    IN  int   Value,
    IN  UINTN Len
    )
{
    UINT8* D = (UINT8*)Dst;
    UINT8  B = (UINT8)Value;

    for (UINTN i = 0; i < Len; i++) {
        D[i] = B;
    }

    return Dst;
}

int
memcmp (
    IN CONST VOID* A,
    IN CONST VOID* B,
    IN UINTN       Len
    )
{
    CONST UINT8* P = (CONST UINT8*)A;
    CONST UINT8* Q = (CONST UINT8*)B;

    for (UINTN i = 0; i < Len; i++) {
        if (P[i] != Q[i]) {
            return (int)P[i] - (int)Q[i];
        }
    }

    return 0;
}
