/**
 * @file console.h
 * @brief Minimal UEFI ConOut and COM1 serial logging helpers.
 */
#pragma once

#include "boot/uefi/efi.h"
#include "runtime/types.h"

EXTERN_C_START

VOID
ConsoleInit (
    IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* ConOut
    );

VOID
ConsoleDisableUefi (
    VOID
    );

VOID
ConsolePrint (
    IN CONST CHAR8* Text
    );

VOID
ConsolePrintHex (
    IN UINT64 Value
    );

VOID
ConsolePrintDec (
    IN UINT64 Value
    );

EXTERN_C_END
