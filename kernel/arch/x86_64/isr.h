#pragma once

#include "runtime/types.h"

typedef struct {
    UINTN ES, DS;
    UINTN R15, R14, R13, R12, R11, R10, R9, R8;
    UINTN SI, DI, BP, DX, CX, BX, AX;
    UINTN VectorNum, ErrorCode;
    UINTN IP, CS, FLAGS, SP, SS;
} PACKED INTERRUPT_FRAME;

#define ISR_ENTRY_COUNT 256

EXTERN UINTN ISRHandlers[ISR_ENTRY_COUNT];

EXTERN
SYSAPI
VOID
PopulateISRHandlers (
    VOID
    );

VOID
SYSAPI
ISRHandler (
    IN INTERRUPT_FRAME* Frame
    );
