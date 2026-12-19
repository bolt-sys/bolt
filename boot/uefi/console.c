#include "boot/uefi/console.h"

#define COM1_PORT 0x3F8

STATIC EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* g_ConOut = NULL;

STATIC
INLINE
VOID
OutByte (
    IN UINT16 Port,
    IN UINT8  Value
    )
{
    __asm__ VOLATILE (
              "outb %0, %1"
              :
              : "a" (Value),
              "Nd" (Port)
              );
}

STATIC
INLINE
UINT8
InByte (
    IN UINT16 Port
    )
{
    UINT8 Value;

    __asm__ VOLATILE (
              "inb %1, %0"
              : "=a" (Value)
              : "Nd" (Port)
              );
    return Value;
}

STATIC
VOID
SerialInit (
    VOID
    )
{
    OutByte (COM1_PORT + 1, 0x00); // Disable interrupts
    OutByte (COM1_PORT + 3, 0x80); // Enable DLAB
    OutByte (COM1_PORT + 0, 0x03); // 38400 baud divisor low byte
    OutByte (COM1_PORT + 1, 0x00); // divisor high byte
    OutByte (COM1_PORT + 3, 0x03); // 8N1
    OutByte (COM1_PORT + 2, 0xC7); // Enable FIFO
    OutByte (COM1_PORT + 4, 0x0B); // IRQs enabled, RTS/DSR set
}

STATIC
VOID
SerialPutChar (
    IN CHAR8 Ch
    )
{
    UINT32 Timeout = 100000;

    while (((InByte (COM1_PORT + 5) & 0x20) == 0) && (Timeout > 0)) {
        Timeout--;
    }

    OutByte (COM1_PORT, (UINT8)Ch);
}

VOID
ConsoleInit (
    IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* ConOut
    )
{
    g_ConOut = ConOut;
    SerialInit ();
}

VOID
ConsoleDisableUefi (
    VOID
    )
{
    g_ConOut = NULL;
}

VOID
ConsolePrint (
    IN CONST CHAR8* Text
    )
{
    CHAR16 WideBuf[128];
    UINTN  Idx;

    if (Text == NULL) {
        return;
    }

    if (g_ConOut == NULL) {
        for (UINTN i = 0; Text[i] != '\0'; i++) {
            CHAR8 Ch = Text[i];

            if (Ch == '\n') {
                SerialPutChar ('\r');
            }

            SerialPutChar (Ch);
        }

        return;
    }

    Idx = 0;
    for (UINTN i = 0; Text[i] != '\0'; i++) {
        CHAR8 Ch = Text[i];

        if (Ch == '\n') {
            if (Idx + 2 >= ARRAY_SIZE (WideBuf)) {
                WideBuf[Idx] = 0;
                g_ConOut->OutputString (g_ConOut, WideBuf);
                Idx = 0;
            }

            WideBuf[Idx++] = '\r';
            WideBuf[Idx++] = '\n';
        } else {
            if (Idx + 1 >= ARRAY_SIZE (WideBuf)) {
                WideBuf[Idx] = 0;
                g_ConOut->OutputString (g_ConOut, WideBuf);
                Idx = 0;
            }

            WideBuf[Idx++] = (CHAR16)(UINT8)Ch;
        }
    }

    if (Idx > 0) {
        WideBuf[Idx] = 0;
        g_ConOut->OutputString (g_ConOut, WideBuf);
    }
}

VOID
ConsolePrintHex (
    IN UINT64 Value
    )
{
    STATIC CONST CHAR8 HexChars[] = "0123456789ABCDEF";
    CHAR8              Buf[19];

    Buf[0] = '0';
    Buf[1] = 'x';
    for (UINTN i = 0; i < 16; i++) {
        UINTN Shift = (15 - i) * 4;
        Buf[2 + i] = HexChars[(Value >> Shift) & 0xFULL];
    }

    Buf[18] = '\0';
    ConsolePrint (Buf);
}

VOID
ConsolePrintDec (
    IN UINT64 Value
    )
{
    CHAR8 Buf[24];
    UINTN Pos = 0;

    if (Value == 0) {
        ConsolePrint ("0");
        return;
    }

    while (Value > 0) {
        Buf[Pos++] = (CHAR8)('0' + (Value % 10));
        Value     /= 10;
    }

    for (UINTN i = 0; i < Pos / 2; i++) {
        CHAR8 Tmp = Buf[i];
        Buf[i]           = Buf[Pos - 1 - i];
        Buf[Pos - 1 - i] = Tmp;
    }

    Buf[Pos] = '\0';
    ConsolePrint (Buf);
}
