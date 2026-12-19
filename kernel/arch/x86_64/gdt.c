#include "kernel/arch/x86_64/gdt.h"

STATIC GDT  g_GDT = {
    .Null       = GDT_NULL32,
    .KernelCode = GDT_SEGMENT32 (0x00000000,0xFFFFF,  GDT_ACCESS_PRESENT | GDT_ACCESS_CODE_DATA | GDT_ACCESS_PRIVILEGE0 | GDT_ACCESS_EXECUTABLE | GDT_ACCESS_READWRITE, GDT_GRANULARITY_4KB | GDT_GRANULARITY_64BIT),
    .KernelData = GDT_SEGMENT32 (0x00000000,0xFFFFF,  GDT_ACCESS_PRESENT | GDT_ACCESS_CODE_DATA | GDT_ACCESS_PRIVILEGE0 | GDT_ACCESS_READWRITE,                         GDT_GRANULARITY_4KB | GDT_GRANULARITY_32BIT),
    .UserData   = GDT_SEGMENT32 (0x00000000, 0xFFFFF, GDT_ACCESS_PRESENT | GDT_ACCESS_CODE_DATA | GDT_ACCESS_PRIVILEGE3 | GDT_ACCESS_READWRITE,                         GDT_GRANULARITY_4KB | GDT_GRANULARITY_32BIT),
    .UserCode   = GDT_SEGMENT32 (0x00000000, 0xFFFFF, GDT_ACCESS_PRESENT | GDT_ACCESS_CODE_DATA | GDT_ACCESS_PRIVILEGE3 | GDT_ACCESS_EXECUTABLE | GDT_ACCESS_READWRITE, GDT_GRANULARITY_4KB | GDT_GRANULARITY_64BIT),
    .TSS        = GDT_NULL64,
};

STATIC GDTR g_GDTPtr = {
    .Limit = sizeof (GDT) - 1,
    .Base  = (UINTN)&g_GDT,
};

/**
 * Initialize the GDT
 **/
VOID
SYSAPI
GDTInit (
    VOID
    )
{
    GDTLoad (&g_GDTPtr);

    GDTReloadSegments (GDT_KERNEL_CS, GDT_KERNEL_DS);
}

/**
 * @brief Loads a GDTR
 *
 * @param gdtr A pointer and length to the effective `GDT`
 */
VOID
SYSAPI
GDTLoad (
    GDTR* gdtr
    )
{
    __asm__ volatile (
        "lgdt %0"
        :
        : "m" (*gdtr)
        : "memory"
    );
}

/**
 * @brief Reloads the segments
 *
 * @param CS Code Segment
 * @param DS Data Segment
 **/
VOID
SYSAPI
GDTReloadSegments (
    UINT16 CS,
    UINT16 DS
    )
{
    UINT64 CodeSeg = CS;

    __asm__ VOLATILE (
              // Data segments
              "movw %[ds], %%ds\n"
              "movw %[ds], %%es\n"
              "movw %[ds], %%fs\n"
              "movw %[ds], %%gs\n"
              "movw %[ds], %%ss\n"

                                        // Code segment
              "pushq %[cs]\n"           // Push the code segment
              "leaq 1f(%%rip), %%rax\n" // Get the address of the next instruction
              "pushq %%rax\n"           // Push the address of the next instruction
              "lretq\n"                 // Load the code segment and jump to the next instruction
              "1:\n"
              :
              :[ds] "r" (DS),
              [cs] "r" (CodeSeg)
              : "rax",
              "memory"
              );
}
