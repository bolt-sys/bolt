.section .text

/*
 * @brief Disables interrupts.
 *
 * @return This function does not return anything.
 */
.globl DisableInterrupts
.type DisableInterrupts, @function
DisableInterrupts:
    cli
    ret
.size DisableInterrupts, . - DisableInterrupts

/*
 * @brief Enables interrupts.
 *
 * @return This function does not return anything.
 */
.globl EnableInterrupts
.type EnableInterrupts, @function
EnableInterrupts:
    sti
    ret
.size EnableInterrupts, . - EnableInterrupts
