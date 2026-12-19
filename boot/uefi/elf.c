#include "boot/uefi/elf.h"

#include "boot/uefi/console.h"
#include "runtime/memory/memory.h"

#define EI_NIDENT         16

#define ELF_CLASS_64      2
#define ELF_DATA_LSB      1
#define ET_EXEC           2
#define ET_DYN            3
#define EM_X86_64         62

#define PT_LOAD           1
#define PT_DYNAMIC        2

#define DT_NULL           0
#define DT_RELA           7
#define DT_RELASZ         8
#define DT_RELAENT        9

#define R_X86_64_RELATIVE 8

typedef struct _ELF64_EHDR {
    UINT8  Ident[EI_NIDENT];
    UINT16 Type;
    UINT16 Machine;
    UINT32 Version;
    UINT64 Entry;
    UINT64 PhOff;
    UINT64 ShOff;
    UINT32 Flags;
    UINT16 EhSize;
    UINT16 PhEntSize;
    UINT16 PhNum;
    UINT16 ShEntSize;
    UINT16 ShNum;
    UINT16 ShStrNdx;
} ELF64_EHDR;

typedef struct _ELF64_PHDR {
    UINT32 Type;
    UINT32 Flags;
    UINT64 Offset;
    UINT64 Vaddr;
    UINT64 Paddr;
    UINT64 FileSz;
    UINT64 MemSz;
    UINT64 Align;
} ELF64_PHDR;

typedef struct _ELF64_DYN {
    INT64  Tag;
    UINT64 Val;
} ELF64_DYN;

typedef struct _ELF64_RELA {
    UINT64 Offset;
    UINT64 Info;
    INT64  Addend;
} ELF64_RELA;

STATIC
EFI_STATUS
ApplyDynamicRelocations (
    IN CONST ELF64_PHDR* DynPhdr,
    IN UINT64            PhysBase,
    IN UINT64            MinVaddr,
    IN UINT64            MaxVaddr,
    IN UINT64            VirtSlide
    )
{
    UINT64           DynCount;
    UINT64           RelaVaddr;
    UINT64           RelaSize;
    UINT64           RelaEntSize;

    CONST ELF64_DYN* Dyn;

    if ((DynPhdr->Vaddr < MinVaddr) || (DynPhdr->Vaddr + DynPhdr->MemSz > MaxVaddr)) {
        ConsolePrint ("ELF: PT_DYNAMIC outside loaded span\n");
        return EFI_LOAD_ERROR;
    }

    Dyn         = (CONST ELF64_DYN*)(PhysBase + (DynPhdr->Vaddr - MinVaddr));
    DynCount    = DynPhdr->MemSz / sizeof (ELF64_DYN);
    RelaVaddr   = 0;
    RelaSize    = 0;
    RelaEntSize = sizeof (ELF64_RELA);

    for (UINT64 i = 0; i < DynCount; i++) {
        if (Dyn[i].Tag == DT_NULL) {
            break;
        }

        if (Dyn[i].Tag == DT_RELA) {
            RelaVaddr = Dyn[i].Val;
        } else if (Dyn[i].Tag == DT_RELASZ) {
            RelaSize = Dyn[i].Val;
        } else if (Dyn[i].Tag == DT_RELAENT) {
            RelaEntSize = Dyn[i].Val;
        }
    }

    if ((RelaVaddr == 0) || (RelaSize == 0)) {
        return EFI_SUCCESS;
    }

    if (RelaEntSize < sizeof (ELF64_RELA)) {
        ConsolePrint ("ELF: invalid DT_RELAENT\n");
        return EFI_LOAD_ERROR;
    }

    if ((RelaVaddr < MinVaddr) || (RelaVaddr + RelaSize > MaxVaddr)) {
        ConsolePrint ("ELF: DT_RELA outside loaded span\n");
        return EFI_LOAD_ERROR;
    }

    UINT64 RelaCount = RelaSize / RelaEntSize;
    UINT64 Applied   = 0;

    for (UINT64 i = 0; i < RelaCount; i++) {
        CONST ELF64_RELA* Rela = (CONST ELF64_RELA*)(PhysBase + (RelaVaddr - MinVaddr) + (i * RelaEntSize));
        UINT32            Type = (UINT32)(Rela->Info & 0xFFFFFFFFULL);

        if (Type == R_X86_64_RELATIVE) {
            if ((Rela->Offset < MinVaddr) || (Rela->Offset + sizeof (UINT64) > MaxVaddr)) {
                ConsolePrint ("ELF: relocation offset out of bounds\n");
                return EFI_LOAD_ERROR;
            }

            UINT64* Target = (UINT64*)(PhysBase + (Rela->Offset - MinVaddr));
            *Target = VirtSlide + (UINT64)Rela->Addend;
            Applied++;
        } else {
            ConsolePrint ("ELF: unsupported relocation type ");
            ConsolePrintDec (Type);
            ConsolePrint ("\n");
            return EFI_UNSUPPORTED;
        }
    }

    ConsolePrint ("ELF: applied ");
    ConsolePrintDec (Applied);
    ConsolePrint (" R_X86_64_RELATIVE relocations\n");
    return EFI_SUCCESS;
}

EFI_STATUS
ElfLoadKernel (
    IN  EFI_BOOT_SERVICES* BootServices,
    IN  CONST UINT8*       FileData,
    IN  UINTN              FileSize,
    OUT LOADED_KERNEL*     Kernel
    )
{
    CONST ELF64_EHDR*    Ehdr;
    CONST ELF64_PHDR*    DynPhdr;
    UINT64               MinVaddr;
    UINT64               MaxVaddr;
    BOOLEAN              HasLoad;
    UINT64               SpanSize;
    UINTN                Pages;
    EFI_PHYSICAL_ADDRESS PhysBase;
    EFI_STATUS           Status;

    if ((BootServices == NULL) || (FileData == NULL) || (Kernel == NULL)) {
        return EFI_INVALID_PARAMETER;
    }

    if (FileSize < sizeof (ELF64_EHDR)) {
        ConsolePrint ("ELF: file too small\n");
        return EFI_LOAD_ERROR;
    }

    Ehdr = (CONST ELF64_EHDR*)FileData;

    if ((Ehdr->Ident[0] != 0x7F) ||
        (Ehdr->Ident[1] != 'E') ||
        (Ehdr->Ident[2] != 'L') ||
        (Ehdr->Ident[3] != 'F'))
    {
        ConsolePrint ("ELF: bad magic\n");
        return EFI_LOAD_ERROR;
    }

    if ((Ehdr->Ident[4] != ELF_CLASS_64) ||
        (Ehdr->Ident[5] != ELF_DATA_LSB) ||
        (Ehdr->Machine != EM_X86_64) ||
        ((Ehdr->Type != ET_EXEC) && (Ehdr->Type != ET_DYN)))
    {
        ConsolePrint ("ELF: unsupported format (expected x86_64 ELF64 EXEC/DYN)\n");
        return EFI_UNSUPPORTED;
    }

    if ((Ehdr->PhEntSize < sizeof (ELF64_PHDR)) ||
        (Ehdr->PhOff + ((UINT64)Ehdr->PhNum * (UINT64)Ehdr->PhEntSize) > FileSize))
    {
        ConsolePrint ("ELF: invalid program header table\n");
        return EFI_LOAD_ERROR;
    }

    RtlZeroMemory (Kernel, sizeof (*Kernel));

    MinVaddr = UINT64_MAX;
    MaxVaddr = 0;
    HasLoad  = FALSE;
    DynPhdr  = NULL;

    for (UINT16 i = 0; i < Ehdr->PhNum; i++) {
        CONST ELF64_PHDR* Phdr = (CONST ELF64_PHDR*)(FileData + Ehdr->PhOff + ((UINTN)i * Ehdr->PhEntSize));

        if (Phdr->Type == PT_DYNAMIC) {
            DynPhdr = Phdr;
            continue;
        }

        if (Phdr->Type != PT_LOAD) {
            continue;
        }

        if (Phdr->MemSz == 0) {
            continue;
        }

        if ((Phdr->FileSz > Phdr->MemSz) || (Phdr->Offset + Phdr->FileSz > FileSize)) {
            ConsolePrint ("ELF: PT_LOAD out of bounds\n");
            return EFI_LOAD_ERROR;
        }

        if (Kernel->SegmentCount >= MAX_LOADED_SEGMENTS) {
            ConsolePrint ("ELF: too many PT_LOAD segments\n");
            return EFI_OUT_OF_RESOURCES;
        }

        UINT64 SegStart = ALIGN_DOWN (Phdr->Vaddr, EFI_PAGE_SIZE);
        UINT64 SegEnd   = ALIGN_UP (Phdr->Vaddr + Phdr->MemSz, EFI_PAGE_SIZE);

        if (SegStart < MinVaddr) {
            MinVaddr = SegStart;
        }

        if (SegEnd > MaxVaddr) {
            MaxVaddr = SegEnd;
        }

        HasLoad = TRUE;
        Kernel->SegmentCount++;
    }

    if ((!HasLoad) || (MaxVaddr <= MinVaddr)) {
        ConsolePrint ("ELF: no loadable segments\n");
        return EFI_LOAD_ERROR;
    }

    SpanSize = MaxVaddr - MinVaddr;
    Pages    = (UINTN)(SpanSize / EFI_PAGE_SIZE);
    PhysBase = 0;

    Status = BootServices->AllocatePages (
                             AllocateAnyPages,
                             (EFI_MEMORY_TYPE)BOLT_EFI_MEMORY_KERNEL,
                             Pages,
                             &PhysBase
                             );
    if (EFI_ERROR (Status)) {
        ConsolePrint ("ELF: AllocatePages failed\n");
        return Status;
    }

    RtlZeroMemory ((VOID*)PhysBase, (UINTN)SpanSize);

    UINT32 SegIdx = 0;

    for (UINT16 i = 0; i < Ehdr->PhNum; i++) {
        CONST ELF64_PHDR* Phdr = (CONST ELF64_PHDR*)(FileData + Ehdr->PhOff + ((UINTN)i * Ehdr->PhEntSize));

        if ((Phdr->Type != PT_LOAD) || (Phdr->MemSz == 0)) {
            continue;
        }

        UINT64 DestPhys = PhysBase + (Phdr->Vaddr - MinVaddr);

        if (Phdr->FileSz > 0) {
            RtlCopyMemory (
              (VOID*)DestPhys,
              (UINTN)Phdr->FileSz,
              FileData + Phdr->Offset,
              (UINTN)Phdr->FileSz
              );
        }

        LOADED_SEGMENT* Seg = &Kernel->Segments[SegIdx++];
        Seg->VirtualAddress  = Phdr->Vaddr;
        Seg->PhysicalAddress = DestPhys;
        Seg->MemorySize      = Phdr->MemSz;
        Seg->Flags           = Phdr->Flags;
        Seg->Reserved        = 0;
    }

    if (DynPhdr != NULL) {
        // The kernel is mapped at its linked virtual address, so virtual slide is 0.
        Status = ApplyDynamicRelocations (DynPhdr, PhysBase, MinVaddr, MaxVaddr, 0);
        if (EFI_ERROR (Status)) {
            BootServices->FreePages (PhysBase, Pages);
            return Status;
        }
    }

    Kernel->EntryPoint   = Ehdr->Entry;
    Kernel->PhysicalBase = PhysBase;
    Kernel->VirtualBase  = MinVaddr;
    Kernel->Size         = SpanSize;

    ConsolePrint ("ELF: kernel loaded phys=");
    ConsolePrintHex (Kernel->PhysicalBase);
    ConsolePrint (" virt=");
    ConsolePrintHex (Kernel->VirtualBase);
    ConsolePrint (" size=");
    ConsolePrintHex (Kernel->Size);
    ConsolePrint (" entry=");
    ConsolePrintHex (Kernel->EntryPoint);
    ConsolePrint ("\n");

    return EFI_SUCCESS;
}
