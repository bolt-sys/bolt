#include "kernel/arch/x86_64/isr.h"

STATIC
INLINE
VOID
SerialOutByte (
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

/**
 * @brief The C part of the ISR handler.
 *
 * @param[in] Frame The interrupt frame.
 **/
VOID
SYSAPI
ISRHandler (
    IN INTERRUPT_FRAME* Frame
    )
{
    // print "X" to serial port
    SerialOutByte (0x3F8, 'X');

    // Halt on unhandled CPU exceptions (except software traps #BP and #OF)
    // so faulting instructions do not loop infinitely.
    if ((Frame != NULL) && (Frame->VectorNum < 32) && (Frame->VectorNum != 3) && (Frame->VectorNum != 4)) {
        for ( ; ;) {
            __asm__ VOLATILE ("cli; hlt");
        }
    }
}
