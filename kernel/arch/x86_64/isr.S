.altmacro

.section .text

.extern ISRHandler

.type ISRCommonHandler, @function
ISRCommonHandler:
    /* Save all the registers, we can pass them to the C ISR Handler. */
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rbp
    pushq %rdi
    pushq %rsi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    /* Save the ds/es registers. */
    xorq %rax, %rax

    movw %ds, %ax
    pushq %rax

    movw %es, %ax
    pushq %rax

    /* Ensure System V ABI DF=0 and kernel data segments are loaded. */
    cld
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es

    /* Call into the C ISR Handler. */
    movq %rsp, %rdi
    call ISRHandler

    /* Restore es/ds in case we swapped cpl. */
    popq %rax
    movw %ax, %es

    popq %rax
    movw %ax, %ds

    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rsi
    popq %rdi
    popq %rbp
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax

    addq $16, %rsp /* Adjust the stack (we pushed error code and vector number). */
    iretq
.size ISRCommonHandler, . - ISRCommonHandler

.macro isr_stub n
isr_\n:
    cli /* Disable interrupts, we don't want to be interrupted while handling an interrupt. */

.if (\n != 8) && (\n != 10) && (\n != 11) && (\n != 12) && (\n != 13) && (\n != 14) && (\n != 17) && (\n != 21) && (\n != 29) && (\n != 30)
    pushq $0 /* We don't have an error code and require one. */
.endif

    pushq $\n /* Push the vector number. */

    jmp ISRCommonHandler /* Keep going into the common handler. */
.endm

/* Register all the ISRs. */
.set i, 0
.rept 256
    isr_stub %i
    .set i, i + 1
.endr

.macro populate_isr_entry n
    leaq isr_\n(%rip), %rsi
    movq %rsi, (\n * 8)(%rdi)
.endm

/*
 * @brief Populates the ISR handlers.
 *        Due to how we link the kernel to handle KASLR, we can't use the GOT to get the ISR handlers.
 *        Instead, we have to use a global variable to store the ISR handlers.
 *
 * @return This function does not return anything.
 */
.globl PopulateISRHandlers
.type PopulateISRHandlers, @function
PopulateISRHandlers:
    pushq %rbp
    movq %rsp, %rbp

    leaq ISRHandlers(%rip), %rdi

    .set i, 0
    .rept 256
        populate_isr_entry %i
        .set i, i + 1
    .endr

    leave
    ret
.size PopulateISRHandlers, . - PopulateISRHandlers

.section .bss
.balign 8
.globl ISRHandlers
.type ISRHandlers, @object
ISRHandlers:
    .space 256 * 8
.size ISRHandlers, . - ISRHandlers
