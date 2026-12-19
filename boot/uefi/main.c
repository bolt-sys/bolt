/**
 * @file main.c
 * @brief Standalone BoltOS x86_64 UEFI bootloader entry point.
 */
#include "boot/protocol/protocol.h"
#include "boot/uefi/console.h"
#include "boot/uefi/efi.h"
#include "boot/uefi/elf.h"
#include "boot/uefi/paging.h"
#include "runtime/memory/memory.h"
#include "runtime/types.h"

#define KERNEL_PATH_UCS2    L"\\boot\\kernel"
#define KERNEL_STACK_PAGES  16U                                  // 64 KiB
#define MAX_EXTRA_MMAP_DESC 32U
#define HHDM_MIN_SIZE       (4ULL * 1024ULL * 1024ULL * 1024ULL) // 4 GiB

#define IA32_EFER_MSR       0xC0000080U
#define EFER_NXE            (1ULL << 11)
#define CR0_WP              (1ULL << 16)

typedef struct _TEMP_GDTR {
    UINT16 Limit;
    UINT64 Base;
} PACKED TEMP_GDTR;

typedef struct _TEMP_GDT_PAGE {
    UINT64    Entries[6];
    TEMP_GDTR Gdtr;
} TEMP_GDT_PAGE;

STATIC
EFI_STATUS
ReadKernelFile (
    IN  EFI_HANDLE         ImageHandle,
    IN  EFI_BOOT_SERVICES* BootServices,
    OUT UINT8**            FileDataOut,
    OUT UINTN*             FileSizeOut,
    OUT UINT64*            ImageBaseOut,
    OUT UINT64*            ImageSizeOut
    )
{
    EFI_LOADED_IMAGE_PROTOCOL*       LoadedImage = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* FileSystem  = NULL;
    EFI_FILE_PROTOCOL*               Root        = NULL;
    EFI_FILE_PROTOCOL*               File        = NULL;
    EFI_FILE_INFO*                   FileInfo    = NULL;
    UINTN                            InfoSize    = 0;
    UINTN                            FileSize    = 0;
    UINT8*                           Buffer      = NULL;
    EFI_STATUS                       Status;

    Status = BootServices->HandleProtocol (
                             ImageHandle,
                             (EFI_GUID*)&EFI_LOADED_IMAGE_PROTOCOL_GUID,
                             (VOID**)&LoadedImage
                             );
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: HandleProtocol(LoadedImage) failed\n");
        return Status;
    }

    *ImageBaseOut = (UINT64)LoadedImage->ImageBase;
    *ImageSizeOut = LoadedImage->ImageSize;

    Status = BootServices->HandleProtocol (
                             LoadedImage->DeviceHandle,
                             (EFI_GUID*)&EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
                             (VOID**)&FileSystem
                             );
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: HandleProtocol(SimpleFileSystem) failed\n");
        return Status;
    }

    Status = FileSystem->OpenVolume (FileSystem, &Root);
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: OpenVolume failed\n");
        return Status;
    }

    Status = Root->Open (Root, &File, (CHAR16*)KERNEL_PATH_UCS2, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: failed to open \\boot\\kernel\n");
        Root->Close (Root);
        return Status;
    }

    InfoSize = sizeof (EFI_FILE_INFO) + 256;
    Status   = BootServices->AllocatePool (EfiLoaderData, InfoSize, (VOID**)&FileInfo);
    if (EFI_ERROR (Status)) {
        File->Close (File);
        Root->Close (Root);
        return Status;
    }

    Status = File->GetInfo (File, (EFI_GUID*)&EFI_FILE_INFO_GUID, &InfoSize, FileInfo);
    if (Status == EFI_BUFFER_TOO_SMALL) {
        BootServices->FreePool (FileInfo);
        FileInfo = NULL;
        Status   = BootServices->AllocatePool (EfiLoaderData, InfoSize, (VOID**)&FileInfo);
        if (EFI_ERROR (Status)) {
            File->Close (File);
            Root->Close (Root);
            return Status;
        }

        Status = File->GetInfo (File, (EFI_GUID*)&EFI_FILE_INFO_GUID, &InfoSize, FileInfo);
    }

    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: GetInfo(\\boot\\kernel) failed\n");
        BootServices->FreePool (FileInfo);
        File->Close (File);
        Root->Close (Root);
        return Status;
    }

    FileSize = (UINTN)FileInfo->FileSize;
    BootServices->FreePool (FileInfo);

    Status = BootServices->AllocatePool (EfiLoaderData, FileSize, (VOID**)&Buffer);
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: AllocatePool for kernel failed\n");
        File->Close (File);
        Root->Close (Root);
        return Status;
    }

    UINTN ReadSize = FileSize;

    Status = File->Read (File, &ReadSize, Buffer);
    File->Close (File);
    Root->Close (Root);

    if (EFI_ERROR (Status) || (ReadSize != FileSize)) {
        ConsolePrint ("BOOT: reading \\boot\\kernel failed\n");
        BootServices->FreePool (Buffer);
        return EFI_ERROR (Status) ? Status : EFI_LOAD_ERROR;
    }

    *FileDataOut = Buffer;
    *FileSizeOut = FileSize;
    return EFI_SUCCESS;
}

STATIC
BOOLEAN
QueryFramebuffer (
    IN  EFI_BOOT_SERVICES* BootServices,
    OUT BOLT_FRAMEBUFFER*  FbOut
    )
{
    EFI_GRAPHICS_OUTPUT_PROTOCOL*         Gop  = NULL;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION* Info = NULL;
    EFI_STATUS                            Status;

    RtlZeroMemory (FbOut, sizeof (*FbOut));

    Status = BootServices->LocateProtocol (
                             (EFI_GUID*)&EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID,
                             NULL,
                             (VOID**)&Gop
                             );
    if (EFI_ERROR (Status) || (Gop == NULL) || (Gop->Mode == NULL) || (Gop->Mode->Info == NULL)) {
        return FALSE;
    }

    if (Gop->Mode->Info->PixelFormat == PixelBltOnly) {
        BOOLEAN FoundLinear = FALSE;

        for (UINT32 ModeIdx = 0; ModeIdx < Gop->Mode->MaxMode; ModeIdx++) {
            UINTN                                 InfoSize = 0;
            EFI_GRAPHICS_OUTPUT_MODE_INFORMATION* ModeInfo = NULL;

            Status = Gop->QueryMode (Gop, ModeIdx, &InfoSize, &ModeInfo);
            if (EFI_ERROR (Status) || (ModeInfo == NULL)) {
                continue;
            }

            if (ModeInfo->PixelFormat != PixelBltOnly) {
                Status = Gop->SetMode (Gop, ModeIdx);
                if (!EFI_ERROR (Status)) {
                    FoundLinear = TRUE;
                    break;
                }
            }
        }

        if (!FoundLinear) {
            return FALSE;
        }
    }

    Info = Gop->Mode->Info;
    if ((Gop->Mode->FrameBufferBase == 0) || (Gop->Mode->FrameBufferSize == 0)) {
        return FALSE;
    }

    FbOut->PhysicalBase      = Gop->Mode->FrameBufferBase;
    FbOut->Size              = Gop->Mode->FrameBufferSize;
    FbOut->Width             = Info->HorizontalResolution;
    FbOut->Height            = Info->VerticalResolution;
    FbOut->PixelsPerScanLine = Info->PixelsPerScanLine;
    FbOut->BitsPerPixel      = 32;

    if (Info->PixelFormat == PixelRedGreenBlueReserved8BitPerColor) {
        FbOut->RedMask      = 0x000000FFU;
        FbOut->GreenMask    = 0x0000FF00U;
        FbOut->BlueMask     = 0x00FF0000U;
        FbOut->ReservedMask = 0xFF000000U;
    } else if (Info->PixelFormat == PixelBlueGreenRedReserved8BitPerColor) {
        FbOut->RedMask      = 0x00FF0000U;
        FbOut->GreenMask    = 0x0000FF00U;
        FbOut->BlueMask     = 0x000000FFU;
        FbOut->ReservedMask = 0xFF000000U;
    } else if (Info->PixelFormat == PixelBitMask) {
        FbOut->RedMask      = Info->PixelInformation.RedMask;
        FbOut->GreenMask    = Info->PixelInformation.GreenMask;
        FbOut->BlueMask     = Info->PixelInformation.BlueMask;
        FbOut->ReservedMask = Info->PixelInformation.ReservedMask;
    } else {
        return FALSE;
    }

    return TRUE;
}

STATIC
UINT64
FindAcpiRsdp (
    IN CONST EFI_SYSTEM_TABLE* SystemTable
    )
{
    UINT64 Acpi1Rsdp = 0;

    for (UINTN i = 0; i < SystemTable->NumberOfTableEntries; i++) {
        CONST EFI_CONFIGURATION_TABLE* Entry = &SystemTable->ConfigurationTable[i];

        if (GUID_EQ (Entry->VendorGuid, EFI_ACPI_20_TABLE_GUID)) {
            return (UINT64)Entry->VendorTable;
        }

        if (GUID_EQ (Entry->VendorGuid, ACPI_TABLE_GUID)) {
            Acpi1Rsdp = (UINT64)Entry->VendorTable;
        }
    }

    return Acpi1Rsdp;
}

STATIC
UINT32
ConvertMemoryType (
    IN UINT32 EfiType
    )
{
    switch (EfiType) {
        case EfiConventionalMemory:
            return BOLT_MEMORY_USABLE;

        case EfiLoaderCode:
        case EfiLoaderData:
        case EfiBootServicesCode:
        case EfiBootServicesData:
            return BOLT_MEMORY_BOOTLOADER_RECLAIMABLE;

        case BOLT_EFI_MEMORY_KERNEL:
            return BOLT_MEMORY_KERNEL_AND_MODULES;

        case EfiACPIReclaimMemory:
            return BOLT_MEMORY_ACPI_RECLAIMABLE;

        case EfiACPIMemoryNVS:
            return BOLT_MEMORY_ACPI_NVS;

        case EfiUnusableMemory:
            return BOLT_MEMORY_BAD_MEMORY;

        case EfiRuntimeServicesCode:
        case EfiRuntimeServicesData:
            return BOLT_MEMORY_EFI_RUNTIME_SERVICES;

        default:
            return BOLT_MEMORY_RESERVED;
    }
}

STATIC
VOID
NormalizeMemoryMap (
    IN  CONST UINT8*           RawMap,
    IN  UINTN                  RawSize,
    IN  UINTN                  DescriptorSize,
    OUT BOLT_MEMORY_MAP_ENTRY* OutEntries,
    IN  UINTN                  MaxOutEntries,
    OUT UINT64*                OutCount
    )
{
    UINTN Count = 0;

    for (UINTN Offset = 0; Offset + DescriptorSize <= RawSize; Offset += DescriptorSize) {
        CONST EFI_MEMORY_DESCRIPTOR* Desc   = (CONST EFI_MEMORY_DESCRIPTOR*)(RawMap + Offset);
        UINT64                       Base   = Desc->PhysicalStart;
        UINT64                       Length = Desc->NumberOfPages * EFI_PAGE_SIZE;
        UINT32                       Type   = ConvertMemoryType (Desc->Type);

        if (Length == 0) {
            continue;
        }

        // Never allow physical page 0 to be marked usable.
        if ((Base == 0) && (Type == BOLT_MEMORY_USABLE)) {
            if (Count < MaxOutEntries) {
                OutEntries[Count].Base     = 0;
                OutEntries[Count].Length   = EFI_PAGE_SIZE;
                OutEntries[Count].Type     = BOLT_MEMORY_RESERVED;
                OutEntries[Count].Reserved = 0;
                Count++;
            }

            if (Length <= EFI_PAGE_SIZE) {
                continue;
            }

            Base   += EFI_PAGE_SIZE;
            Length -= EFI_PAGE_SIZE;
        }

        if (Count >= MaxOutEntries) {
            break;
        }

        OutEntries[Count].Base     = Base;
        OutEntries[Count].Length   = Length;
        OutEntries[Count].Type     = Type;
        OutEntries[Count].Reserved = 0;
        Count++;
    }

    // Insertion sort by Base ascending.
    for (UINTN i = 1; i < Count; i++) {
        BOLT_MEMORY_MAP_ENTRY Key = OutEntries[i];
        UINTN                 j   = i;

        while ((j > 0) && (OutEntries[j - 1].Base > Key.Base)) {
            OutEntries[j] = OutEntries[j - 1];
            j--;
        }

        OutEntries[j] = Key;
    }

    // Coalesce adjacent entries of the same type.
    if (Count > 0) {
        UINTN Write = 0;

        for (UINTN Read = 1; Read < Count; Read++) {
            BOLT_MEMORY_MAP_ENTRY* Prev = &OutEntries[Write];
            BOLT_MEMORY_MAP_ENTRY* Curr = &OutEntries[Read];

            if ((Prev->Type == Curr->Type) && ((Prev->Base + Prev->Length) == Curr->Base)) {
                Prev->Length += Curr->Length;
            } else {
                Write++;
                OutEntries[Write] = *Curr;
            }
        }

        Count = Write + 1;
    }

    *OutCount = (UINT64)Count;
}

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
UINT64
ReadMsr (
    IN UINT32 Msr
    )
{
    UINT32 Low  = 0;
    UINT32 High = 0;

    __asm__ VOLATILE (
              "rdmsr"
              : "=a" (Low),
              "=d" (High)
              : "c" (Msr)
              );
    return ((UINT64)High << 32) | (UINT64)Low;
}

STATIC
INLINE
VOID
WriteMsr (
    IN UINT32 Msr,
    IN UINT64 Value
    )
{
    __asm__ VOLATILE (
              "wrmsr"
              :
              : "c" (Msr),
              "a" ((UINT32)Value),
              "d" ((UINT32)(Value >> 32))
              );
}

STATIC
NORETURN
VOID
JumpToKernel (
    IN UINT64  Pml4Phys,
    IN UINT64  GdtrVirt,
    IN UINT64  StackTopVirt,
    IN UINT64  BootInfoVirt,
    IN UINT64  KernelEntryVirt,
    IN BOOLEAN EnableNx
    )
{
    UINT64 Cr0 = 0;

    if (EnableNx) {
        UINT64 Efer = ReadMsr (IA32_EFER_MSR);
        WriteMsr (IA32_EFER_MSR, Efer | EFER_NXE);
    }

    __asm__ VOLATILE ("mov %%cr0, %0" : "=r" (Cr0));
    Cr0 |= CR0_WP;
    __asm__ VOLATILE ("mov %0, %%cr0" : : "r" (Cr0) : "memory");

    __asm__ VOLATILE (
              "mov %[pml4], %%cr3\n"
              "mov %[stack], %%rsp\n"
              "lgdt (%[gdtr])\n"
              "mov $0x20, %%ax\n"
              "mov %%ax, %%ds\n"
              "mov %%ax, %%es\n"
              "mov %%ax, %%fs\n"
              "mov %%ax, %%gs\n"
              "mov %%ax, %%ss\n"
              "pushq $0x10\n"
              "leaq 1f(%%rip), %%rax\n"
              "pushq %%rax\n"
              "lretq\n"
              "1:\n"
              "pushq $0\n"
              "jmp *%[entry]\n"
              :
              :[pml4] "r" (Pml4Phys),
              [gdtr] "r" (GdtrVirt),
              [stack] "r" (StackTopVirt),
              [bootinfo] "D" (BootInfoVirt),
              [entry] "r" (KernelEntryVirt)
              : "rax",
              "memory"
              );

    __builtin_unreachable ();
}

EFI_STATUS
EFIAPI
EfiMain (
    IN EFI_HANDLE        ImageHandle,
    IN EFI_SYSTEM_TABLE* SystemTable
    )
{
    EFI_BOOT_SERVICES*   BootServices = SystemTable->BootServices;
    UINT8*               KernelFile   = NULL;
    UINTN                KernelFileSz = 0;
    UINT64               ImageBase    = 0;
    UINT64               ImageSize    = 0;
    LOADED_KERNEL        Kernel;
    BOLT_FRAMEBUFFER     Framebuffer;
    BOOLEAN              HasFramebuffer;
    UINT64               AcpiRsdp;
    UINTN                RawMapSize   = 0;
    UINTN                MapKey       = 0;
    UINTN                DescSize     = 0;
    UINT32               DescVersion  = 0;
    EFI_PHYSICAL_ADDRESS RawMapPhys   = 0;
    EFI_PHYSICAL_ADDRESS BootInfoPhys = 0;
    EFI_PHYSICAL_ADDRESS NormMapPhys  = 0;
    EFI_PHYSICAL_ADDRESS StackPhys    = 0;
    EFI_PHYSICAL_ADDRESS GdtPhys      = 0;
    PAGE_TABLE_BUILDER   Paging;
    EFI_STATUS           Status;

    ConsoleInit (SystemTable->ConOut);
    ConsolePrint ("\nBoltOS UEFI Bootloader v1\n");

    Status = ReadKernelFile (
               ImageHandle,
               BootServices,
               &KernelFile,
               &KernelFileSz,
               &ImageBase,
               &ImageSize
               );
    if (EFI_ERROR (Status)) {
        goto Halt;
    }

    ConsolePrint ("BOOT: read \\boot\\kernel (");
    ConsolePrintDec (KernelFileSz);
    ConsolePrint (" bytes)\n");

    Status = ElfLoadKernel (BootServices, KernelFile, KernelFileSz, &Kernel);
    BootServices->FreePool (KernelFile);
    KernelFile = NULL;
    if (EFI_ERROR (Status)) {
        goto Halt;
    }

    HasFramebuffer = QueryFramebuffer (BootServices, &Framebuffer);
    if (HasFramebuffer) {
        ConsolePrint ("BOOT: GOP framebuffer ");
        ConsolePrintDec (Framebuffer.Width);
        ConsolePrint ("x");
        ConsolePrintDec (Framebuffer.Height);
        ConsolePrint (" @ ");
        ConsolePrintHex (Framebuffer.PhysicalBase);
        ConsolePrint ("\n");
    }

    AcpiRsdp = FindAcpiRsdp (SystemTable);
    if (AcpiRsdp != 0) {
        ConsolePrint ("BOOT: ACPI RSDP @ ");
        ConsolePrintHex (AcpiRsdp);
        ConsolePrint ("\n");
    }

    // Dry-run GetMemoryMap to size buffers and discover maximum physical address.
    Status = BootServices->GetMemoryMap (&RawMapSize, NULL, &MapKey, &DescSize, &DescVersion);
    if ((Status != EFI_BUFFER_TOO_SMALL) || (DescSize == 0)) {
        ConsolePrint ("BOOT: initial GetMemoryMap failed\n");
        goto Halt;
    }

    UINTN DryBufSize  = RawMapSize + (MAX_EXTRA_MMAP_DESC * DescSize);
    UINTN DryBufPages = (DryBufSize + EFI_PAGE_SIZE - 1) / EFI_PAGE_SIZE;

    Status = BootServices->AllocatePages (AllocateAnyPages, EfiLoaderData, DryBufPages, &RawMapPhys);
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: AllocatePages(RawMap) failed\n");
        goto Halt;
    }

    UINTN DrySize = DryBufPages * EFI_PAGE_SIZE;

    Status = BootServices->GetMemoryMap (
                             &DrySize,
                             (EFI_MEMORY_DESCRIPTOR*)RawMapPhys,
                             &MapKey,
                             &DescSize,
                             &DescVersion
                             );
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: dry-run GetMemoryMap failed\n");
        goto Halt;
    }

    UINT64 MaxPhys = HHDM_MIN_SIZE;

    for (UINTN Off = 0; Off + DescSize <= DrySize; Off += DescSize) {
        CONST EFI_MEMORY_DESCRIPTOR* Desc = (CONST EFI_MEMORY_DESCRIPTOR*)(RawMapPhys + Off);
        UINT64                       End  = Desc->PhysicalStart + (Desc->NumberOfPages * EFI_PAGE_SIZE);

        if ((Desc->Type == EfiConventionalMemory) ||
            (Desc->Type == EfiLoaderCode) ||
            (Desc->Type == EfiLoaderData) ||
            (Desc->Type == EfiBootServicesCode) ||
            (Desc->Type == EfiBootServicesData) ||
            (Desc->Type == EfiACPIReclaimMemory) ||
            (Desc->Type == EfiACPIMemoryNVS) ||
            (Desc->Type == EfiRuntimeServicesCode) ||
            (Desc->Type == EfiRuntimeServicesData) ||
            (Desc->Type == BOLT_EFI_MEMORY_KERNEL))
        {
            if (End > MaxPhys) {
                MaxPhys = End;
            }
        }
    }

    UINTN MaxNormEntries = (DryBufPages * EFI_PAGE_SIZE / DescSize) + 16;
    UINTN NormMapPages   = ((MaxNormEntries * sizeof (BOLT_MEMORY_MAP_ENTRY)) + EFI_PAGE_SIZE - 1) / EFI_PAGE_SIZE;

    if (EFI_ERROR (BootServices->AllocatePages (AllocateAnyPages, EfiLoaderData, 1, &BootInfoPhys)) ||
        EFI_ERROR (BootServices->AllocatePages (AllocateAnyPages, EfiLoaderData, NormMapPages, &NormMapPhys)) ||
        EFI_ERROR (BootServices->AllocatePages (AllocateAnyPages, EfiLoaderData, KERNEL_STACK_PAGES, &StackPhys)) ||
        EFI_ERROR (BootServices->AllocatePages (AllocateAnyPages, EfiLoaderData, 1, &GdtPhys)))
    {
        ConsolePrint ("BOOT: failed to allocate handoff buffers\n");
        goto Halt;
    }

    RtlZeroMemory ((VOID*)BootInfoPhys, EFI_PAGE_SIZE);
    RtlZeroMemory ((VOID*)NormMapPhys, NormMapPages * EFI_PAGE_SIZE);
    RtlZeroMemory ((VOID*)StackPhys, KERNEL_STACK_PAGES * EFI_PAGE_SIZE);
    RtlZeroMemory ((VOID*)GdtPhys, EFI_PAGE_SIZE);

    // Build page tables.
    Status = PagingInit (BootServices, &Paging);
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: PagingInit failed\n");
        goto Halt;
    }

    // HHDM for [0, MaxPhys).
    Status = PagingMapRange2M (
               &Paging,
               BOLT_HHDM_OFFSET,
               0,
               MaxPhys,
               PAGE_RW | PAGE_NX
               );
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: PagingMapRange2M(HHDM) failed\n");
        goto Halt;
    }

    // Ensure framebuffer is mapped in HHDM even if it sits above MaxPhys.
    if (HasFramebuffer && ((Framebuffer.PhysicalBase + Framebuffer.Size) > MaxPhys)) {
        UINT64 FbStart = ALIGN_DOWN (Framebuffer.PhysicalBase, PAGE_SIZE_2M);
        UINT64 FbEnd   = ALIGN_UP (Framebuffer.PhysicalBase + Framebuffer.Size, PAGE_SIZE_2M);

        Status = PagingMapRange2M (
                   &Paging,
                   BOLT_HHDM_OFFSET + FbStart,
                   FbStart,
                   FbEnd - FbStart,
                   PAGE_RW | PAGE_NX
                   );
        if (EFI_ERROR (Status)) {
            ConsolePrint ("BOOT: PagingMapRange2M(FB) failed\n");
            goto Halt;
        }
    }

    // Kernel PT_LOAD segments with W^X.
    Status = PagingMapKernel (&Paging, &Kernel);
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: PagingMapKernel failed\n");
        goto Halt;
    }

    // Identity-map the bootloader image so the CR3 switch trampoline stays executable.
    Status = PagingMapRange4K (
               &Paging,
               ImageBase,
               ImageBase,
               ImageSize,
               PAGE_RW
               );
    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: PagingMapRange4K(bootloader) failed\n");
        goto Halt;
    }

    // Prepare temporary 64-bit GDT matching BoltOS selectors (0x10 CS, 0x20 DS).
    TEMP_GDT_PAGE* GdtPage = (TEMP_GDT_PAGE*)GdtPhys;

    GdtPage->Entries[0] = 0x0000000000000000ULL; // 0x00: Null
    GdtPage->Entries[1] = 0x0000000000000000ULL; // 0x08: Unused
    GdtPage->Entries[2] = 0x00AF9A000000FFFFULL; // 0x10: 64-bit Kernel Code
    GdtPage->Entries[3] = 0x0000000000000000ULL; // 0x18: Unused
    GdtPage->Entries[4] = 0x00AF92000000FFFFULL; // 0x20: 64-bit Kernel Data
    GdtPage->Entries[5] = 0x0000000000000000ULL; // 0x28: Unused
    GdtPage->Gdtr.Limit = (UINT16)(sizeof (GdtPage->Entries) - 1);
    GdtPage->Gdtr.Base  = BOLT_HHDM_OFFSET + (UINT64)&GdtPage->Entries[0];

    ConsolePrint ("BOOT: exiting boot services and jumping to kernel\n");
    ConsoleDisableUefi ();

    // Retry loop with ZERO allocations or console prints inside.
    UINTN RawMapCapacity = DryBufPages * EFI_PAGE_SIZE;
    UINTN FinalMapSize   = 0;

    for (UINTN Attempt = 0; Attempt < 16; Attempt++) {
        FinalMapSize = RawMapCapacity;
        Status       = BootServices->GetMemoryMap (
                                       &FinalMapSize,
                                       (EFI_MEMORY_DESCRIPTOR*)RawMapPhys,
                                       &MapKey,
                                       &DescSize,
                                       &DescVersion
                                       );
        if (EFI_ERROR (Status)) {
            goto Halt;
        }

        Status = BootServices->ExitBootServices (ImageHandle, MapKey);
        if (!EFI_ERROR (Status)) {
            break;
        }
    }

    if (EFI_ERROR (Status)) {
        ConsolePrint ("BOOT: ExitBootServices failed\n");
        goto Halt;
    }

    __asm__ VOLATILE ("cli; cld" : : : "memory");

    // Mask legacy 8259 PICs.
    OutByte (0x21, 0xFF);
    OutByte (0xA1, 0xFF);

    BOLT_MEMORY_MAP_ENTRY* NormEntries = (BOLT_MEMORY_MAP_ENTRY*)NormMapPhys;
    UINT64                 NormCount   = 0;

    NormalizeMemoryMap (
      (CONST UINT8*)RawMapPhys,
      FinalMapSize,
      DescSize,
      NormEntries,
      MaxNormEntries,
      &NormCount
      );

    BOLT_BOOT_INFO* BootInfo = (BOLT_BOOT_INFO*)BootInfoPhys;

    BootInfo->Magic                  = BOLT_BOOT_MAGIC;
    BootInfo->Version                = BOLT_BOOT_VERSION;
    BootInfo->Flags                  = BOLT_BOOT_FLAG_EFI_SYSTEM_TABLE;
    BootInfo->HhdmOffset             = BOLT_HHDM_OFFSET;
    BootInfo->KernelPhysicalBase     = Kernel.PhysicalBase;
    BootInfo->KernelVirtualBase      = Kernel.VirtualBase;
    BootInfo->KernelSize             = Kernel.Size;
    BootInfo->MemoryMap.Entries      = (BOLT_MEMORY_MAP_ENTRY*)(BOLT_HHDM_OFFSET + NormMapPhys);
    BootInfo->MemoryMap.EntryCount   = NormCount;
    BootInfo->EfiSystemTablePhysical = (UINT64)SystemTable;

    if (HasFramebuffer) {
        BootInfo->Flags      |= BOLT_BOOT_FLAG_FRAMEBUFFER;
        BootInfo->Framebuffer = Framebuffer;
    }

    if (AcpiRsdp != 0) {
        BootInfo->Flags           |= BOLT_BOOT_FLAG_ACPI_RSDP;
        BootInfo->AcpiRsdpPhysical = AcpiRsdp;
    }

    UINT64 StackTopVirt = BOLT_HHDM_OFFSET + StackPhys + (KERNEL_STACK_PAGES * EFI_PAGE_SIZE);
    UINT64 GdtrVirt     = BOLT_HHDM_OFFSET + (UINT64)&GdtPage->Gdtr;
    UINT64 BootInfoVirt = BOLT_HHDM_OFFSET + BootInfoPhys;

    JumpToKernel (
      (UINT64)Paging.Pml4,
      GdtrVirt,
      StackTopVirt,
      BootInfoVirt,
      Kernel.EntryPoint,
      Paging.NxSupported
      );

Halt:
    __asm__ VOLATILE ("cli");
    for ( ; ;) {
        __asm__ VOLATILE ("hlt");
    }
}
