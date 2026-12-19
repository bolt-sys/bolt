#include "kernel/arch/x86_64/idt.h"

#include "kernel/arch/x86_64/gdt.h"
#include "kernel/arch/x86_64/interrupts.h"
#include "kernel/arch/x86_64/isr.h"

IDT_ENTRY64  g_IDT[IDT_ENTRY_COUNT] = { 0 };

UINT8        g_InterruptGates[32] = {
    IDT_TYPE_INTERRUPT_GATE,     // Divide by zero
    IDT_TYPE_INTERRUPT_GATE,     // Debug
    IDT_TYPE_INTERRUPT_GATE,     // Non maskable interrupt
    IDT_TYPE_INTERRUPT_GATE,     // Breakpoint
    IDT_TYPE_INTERRUPT_GATE,     // Overflow
    IDT_TYPE_INTERRUPT_GATE,     // Bound range exceeded
    IDT_TYPE_INTERRUPT_GATE,     // Invalid opcode
    IDT_TYPE_INTERRUPT_GATE,     // Device not available
    IDT_TYPE_INTERRUPT_GATE,     // Double fault
    IDT_TYPE_INTERRUPT_GATE,     // Coprocessor segment overrun
    IDT_TYPE_INTERRUPT_GATE,     // Invalid TSS
    IDT_TYPE_INTERRUPT_GATE,     // Segment not present
    IDT_TYPE_INTERRUPT_GATE,     // Stack segment fault
    IDT_TYPE_INTERRUPT_GATE,     // General protection fault
    IDT_TYPE_INTERRUPT_GATE,     // Page fault
    0,                           // Reserved
    IDT_TYPE_INTERRUPT_GATE,     // x87 floating point exception
    IDT_TYPE_INTERRUPT_GATE,     // Alignment check
    IDT_TYPE_INTERRUPT_GATE,     // Machine check
    IDT_TYPE_INTERRUPT_GATE,     // SIMD floating point exception
    IDT_TYPE_INTERRUPT_GATE,     // Virtualization exception
    IDT_TYPE_INTERRUPT_GATE,     // Control protection exception (#CP)
    0,                           // Reserved
    0,                           // Reserved
    0,                           // Reserved
    0,                           // Reserved
    0,                           // Reserved
    0,                           // Reserved
    IDT_TYPE_INTERRUPT_GATE,     // Hypervisor injection exception (#HV)
    IDT_TYPE_INTERRUPT_GATE,     // VMM communication exception (#VC)
    IDT_TYPE_INTERRUPT_GATE,     // Security exception (#SX)
    0,                           // Reserved
};

/**
 * @brief Initializes the IDT.
 **/
VOID
SYSAPI
IDTInit (
    VOID
    )
{
    UINT8 InterruptGate;

    // Disable interrupts while we're setting up the IDT
    // we cannot handle interrupts at this stage.
    DisableInterrupts ();

    // Before we can do anything, we need to populate the ISR Handlers itself.
    PopulateISRHandlers ();

    for (UINTN i = 0; i < IDT_ENTRY_COUNT; ++i) {
        InterruptGate = IDT_TYPE_INTERRUPT_GATE;

        if (i < 32) {
            InterruptGate = g_InterruptGates[i];
        }

        g_IDT[i].Low.BaseLow       = ISRHandlers[i] & 0xFFFF;
        g_IDT[i].Low.Selector      = GDT_KERNEL_CS;
        g_IDT[i].Low.IST           = 0;
        g_IDT[i].Low.TypeAttribute = InterruptGate;
        g_IDT[i].Low.BaseHigh      = (ISRHandlers[i] >> 16) & 0xFFFF;
        g_IDT[i].BaseHighExtended  = (ISRHandlers[i] >> 32) & 0xFFFFFFFF;
        g_IDT[i].Reserved          = 0;
    }

    IDTR IDTR = {
        .Limit = sizeof (g_IDT) - 1,
        .Base  = (UINTN)g_IDT
    };

    IDTLoad (&IDTR);
}
