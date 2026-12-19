.section .text

/*
 * @brief Loads an IDTR.
 *
 * @param[in] RDI - The IDTR to load.
 *
 * @return This function does not return anything.
 */
.globl IDTLoad
.type IDTLoad, @function
IDTLoad:
    lidtq (%rdi)
    ret
.size IDTLoad, . - IDTLoad
