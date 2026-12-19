/**
 * @file efi.h
 * @brief Minimal freestanding UEFI 2.x specification definitions for BoltOS bootloader.
 */
#pragma once

#include "runtime/guid.h"
#include "runtime/types.h"

EXTERN_C_START

#define EFIAPI __attribute__((ms_abi))

typedef UINTN  EFI_STATUS;
typedef VOID*  EFI_HANDLE;
typedef VOID*  EFI_EVENT;
typedef UINT64 EFI_PHYSICAL_ADDRESS;
typedef UINT64 EFI_VIRTUAL_ADDRESS;
typedef GUID   EFI_GUID;

#define EFI_ERROR_BIT          (1ULL << 63)
#define EFI_ERROR(_Status) (((_Status) & EFI_ERROR_BIT) != 0)
#define EFI_SUCCESS            0ULL
#define EFI_LOAD_ERROR         (EFI_ERROR_BIT | 1ULL)
#define EFI_INVALID_PARAMETER  (EFI_ERROR_BIT | 2ULL)
#define EFI_UNSUPPORTED        (EFI_ERROR_BIT | 3ULL)
#define EFI_BAD_BUFFER_SIZE    (EFI_ERROR_BIT | 4ULL)
#define EFI_BUFFER_TOO_SMALL   (EFI_ERROR_BIT | 5ULL)
#define EFI_NOT_READY          (EFI_ERROR_BIT | 6ULL)
#define EFI_DEVICE_ERROR       (EFI_ERROR_BIT | 7ULL)
#define EFI_OUT_OF_RESOURCES   (EFI_ERROR_BIT | 9ULL)
#define EFI_NOT_FOUND          (EFI_ERROR_BIT | 14ULL)

// Custom OS loader memory type for the loaded kernel (>= 0x80000000 per UEFI spec).
#define BOLT_EFI_MEMORY_KERNEL 0x80000000U

typedef enum _EFI_ALLOCATE_TYPE {
    AllocateAnyPages   = 0,
    AllocateMaxAddress = 1,
    AllocateAddress    = 2,
    MaxAllocateType    = 3
} EFI_ALLOCATE_TYPE;

typedef enum _EFI_MEMORY_TYPE {
    EfiReservedMemoryType      = 0,
    EfiLoaderCode              = 1,
    EfiLoaderData              = 2,
    EfiBootServicesCode        = 3,
    EfiBootServicesData        = 4,
    EfiRuntimeServicesCode     = 5,
    EfiRuntimeServicesData     = 6,
    EfiConventionalMemory      = 7,
    EfiUnusableMemory          = 8,
    EfiACPIReclaimMemory       = 9,
    EfiACPIMemoryNVS           = 10,
    EfiMemoryMappedIO          = 11,
    EfiMemoryMappedIOPortSpace = 12,
    EfiPalCode                 = 13,
    EfiPersistentMemory        = 14,
    EfiMaxMemoryType           = 15
} EFI_MEMORY_TYPE;

typedef struct _EFI_MEMORY_DESCRIPTOR {
    UINT32               Type;
    UINT32               Pad;
    EFI_PHYSICAL_ADDRESS PhysicalStart;
    EFI_VIRTUAL_ADDRESS  VirtualStart;
    UINT64               NumberOfPages;
    UINT64               Attribute;
} EFI_MEMORY_DESCRIPTOR;

#define EFI_PAGE_SIZE 4096ULL

typedef struct _EFI_TIME {
    UINT16 Year;
    UINT8  Month;
    UINT8  Day;
    UINT8  Hour;
    UINT8  Minute;
    UINT8  Second;
    UINT8  Pad1;
    UINT32 Nanosecond;
    INT16  TimeZone;
    UINT8  Daylight;
    UINT8  Pad2;
} EFI_TIME;

typedef struct _EFI_TABLE_HEADER {
    UINT64 Signature;
    UINT32 Revision;
    UINT32 HeaderSize;
    UINT32 CRC32;
    UINT32 Reserved;
} EFI_TABLE_HEADER;

STATIC_ASSERT (sizeof (EFI_TABLE_HEADER) == 24, "EFI_TABLE_HEADER size mismatch");

// ------------------------------------------------------------ Text Output

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;

typedef EFI_STATUS                              (EFIAPI* EFI_TEXT_RESET)(
    IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This,
    IN BOOLEAN                          ExtendedVerification
    );

typedef EFI_STATUS (EFIAPI* EFI_TEXT_STRING)(
    IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This,
    IN CHAR16*                          String
    );

struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    EFI_TEXT_RESET  Reset;
    EFI_TEXT_STRING OutputString;
    VOID*           TestString;
    VOID*           QueryMode;
    VOID*           SetMode;
    VOID*           SetAttribute;
    VOID*           ClearScreen;
    VOID*           SetCursorPosition;
    VOID*           EnableCursor;
    VOID*           Mode;
};

// ----------------------------------------------------------- Boot Services

typedef EFI_STATUS (EFIAPI* EFI_ALLOCATE_PAGES)(
    IN     EFI_ALLOCATE_TYPE     Type,
    IN     EFI_MEMORY_TYPE       MemoryType,
    IN     UINTN                 Pages,
    IN OUT EFI_PHYSICAL_ADDRESS* Memory
    );

typedef EFI_STATUS (EFIAPI* EFI_FREE_PAGES)(
    IN EFI_PHYSICAL_ADDRESS Memory,
    IN UINTN                Pages
    );

typedef EFI_STATUS (EFIAPI* EFI_GET_MEMORY_MAP)(
    IN OUT UINTN*                 MemoryMapSize,
    IN OUT EFI_MEMORY_DESCRIPTOR* MemoryMap,
    OUT    UINTN*                 MapKey,
    OUT    UINTN*                 DescriptorSize,
    OUT    UINT32*                DescriptorVersion
    );

typedef EFI_STATUS (EFIAPI* EFI_ALLOCATE_POOL)(
    IN  EFI_MEMORY_TYPE PoolType,
    IN  UINTN           Size,
    OUT VOID**          Buffer
    );

typedef EFI_STATUS (EFIAPI* EFI_FREE_POOL)(
    IN VOID* Buffer
    );

typedef EFI_STATUS (EFIAPI* EFI_HANDLE_PROTOCOL)(
    IN  EFI_HANDLE Handle,
    IN  EFI_GUID*  Protocol,
    OUT VOID**     Interface
    );

typedef EFI_STATUS (EFIAPI* EFI_EXIT_BOOT_SERVICES)(
    IN EFI_HANDLE ImageHandle,
    IN UINTN      MapKey
    );

typedef EFI_STATUS (EFIAPI* EFI_LOCATE_PROTOCOL)(
    IN  EFI_GUID* Protocol,
    IN  VOID*     Registration OPTIONAL,
    OUT VOID**    Interface
    );

typedef struct _EFI_BOOT_SERVICES {
    EFI_TABLE_HEADER       Hdr;

    VOID*                  RaiseTPL;
    VOID*                  RestoreTPL;

    EFI_ALLOCATE_PAGES     AllocatePages;
    EFI_FREE_PAGES         FreePages;
    EFI_GET_MEMORY_MAP     GetMemoryMap;
    EFI_ALLOCATE_POOL      AllocatePool;
    EFI_FREE_POOL          FreePool;

    VOID*                  CreateEvent;
    VOID*                  SetTimer;
    VOID*                  WaitForEvent;
    VOID*                  SignalEvent;
    VOID*                  CloseEvent;
    VOID*                  CheckEvent;

    VOID*                  InstallProtocolInterface;
    VOID*                  ReinstallProtocolInterface;
    VOID*                  UninstallProtocolInterface;
    EFI_HANDLE_PROTOCOL    HandleProtocol;
    VOID*                  Reserved;
    VOID*                  RegisterProtocolNotify;
    VOID*                  LocateHandle;
    VOID*                  LocateDevicePath;
    VOID*                  InstallConfigurationTable;

    VOID*                  LoadImage;
    VOID*                  StartImage;
    VOID*                  Exit;
    VOID*                  UnloadImage;
    EFI_EXIT_BOOT_SERVICES ExitBootServices;

    VOID*                  GetNextMonotonicCount;
    VOID*                  Stall;
    VOID*                  SetWatchdogTimer;

    VOID*                  ConnectController;
    VOID*                  DisconnectController;

    VOID*                  OpenProtocol;
    VOID*                  CloseProtocol;
    VOID*                  OpenProtocolInformation;

    VOID*                  ProtocolsPerHandle;
    VOID*                  LocateHandleBuffer;
    EFI_LOCATE_PROTOCOL    LocateProtocol;
    VOID*                  InstallMultipleProtocolInterfaces;
    VOID*                  UninstallMultipleProtocolInterfaces;

    VOID*                  CalculateCrc32;

    VOID*                  CopyMem;
    VOID*                  SetMem;
    VOID*                  CreateEventEx;
} EFI_BOOT_SERVICES;

STATIC_ASSERT (__builtin_offsetof (EFI_BOOT_SERVICES, AllocatePages) == 40, "AllocatePages offset mismatch");
STATIC_ASSERT (__builtin_offsetof (EFI_BOOT_SERVICES, GetMemoryMap) == 56, "GetMemoryMap offset mismatch");
STATIC_ASSERT (__builtin_offsetof (EFI_BOOT_SERVICES, HandleProtocol) == 152, "HandleProtocol offset mismatch");
STATIC_ASSERT (__builtin_offsetof (EFI_BOOT_SERVICES, ExitBootServices) == 232, "ExitBootServices offset mismatch");
STATIC_ASSERT (__builtin_offsetof (EFI_BOOT_SERVICES, LocateProtocol) == 320, "LocateProtocol offset mismatch");
STATIC_ASSERT (sizeof (EFI_BOOT_SERVICES) == 376, "EFI_BOOT_SERVICES size mismatch");

// ----------------------------------------------------- Configuration Table

typedef struct _EFI_CONFIGURATION_TABLE {
    EFI_GUID VendorGuid;
    VOID*    VendorTable;
} EFI_CONFIGURATION_TABLE;

// ------------------------------------------------------------ System Table

typedef struct _EFI_SYSTEM_TABLE {
    EFI_TABLE_HEADER                 Hdr;
    CHAR16*                          FirmwareVendor;
    UINT32                           FirmwareRevision;
    EFI_HANDLE                       ConsoleInHandle;
    VOID*                            ConIn;
    EFI_HANDLE                       ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* ConOut;
    EFI_HANDLE                       StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* StdErr;
    VOID*                            RuntimeServices;
    EFI_BOOT_SERVICES*               BootServices;
    UINTN                            NumberOfTableEntries;
    EFI_CONFIGURATION_TABLE*         ConfigurationTable;
} EFI_SYSTEM_TABLE;

STATIC_ASSERT (__builtin_offsetof (EFI_SYSTEM_TABLE, ConOut) == 64, "ConOut offset mismatch");
STATIC_ASSERT (__builtin_offsetof (EFI_SYSTEM_TABLE, BootServices) == 96, "BootServices offset mismatch");
STATIC_ASSERT (sizeof (EFI_SYSTEM_TABLE) == 120, "EFI_SYSTEM_TABLE size mismatch");

// ----------------------------------------------------- Loaded Image Protocol

DEFINE_GUID (
  EFI_LOADED_IMAGE_PROTOCOL_GUID,
  0x5B1B31A1,
  0x9562,
  0x11D2,
  0x8E,
  0x3F,
  0x00,
  0xA0,
  0xC9,
  0x69,
  0x72,
  0x3B
  );

typedef struct _EFI_LOADED_IMAGE_PROTOCOL {
    UINT32            Revision;
    EFI_HANDLE        ParentHandle;
    EFI_SYSTEM_TABLE* SystemTable;
    EFI_HANDLE        DeviceHandle;
    VOID*             FilePath;
    VOID*             Reserved;
    UINT32            LoadOptionsSize;
    VOID*             LoadOptions;
    VOID*             ImageBase;
    UINT64            ImageSize;
    EFI_MEMORY_TYPE   ImageCodeType;
    EFI_MEMORY_TYPE   ImageDataType;
    VOID*             Unload;
} EFI_LOADED_IMAGE_PROTOCOL;

// ------------------------------------------------ File System & File Protocol

#define EFI_FILE_MODE_READ 0x0000000000000001ULL

DEFINE_GUID (
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
  0x0964E5B22,
  0x6459,
  0x11D2,
  0x8E,
  0x39,
  0x00,
  0xA0,
  0xC9,
  0x69,
  0x72,
  0x3B
  );

DEFINE_GUID (
  EFI_FILE_INFO_GUID,
  0x09576E92,
  0x6D3F,
  0x11D2,
  0x8E,
  0x39,
  0x00,
  0xA0,
  0xC9,
  0x69,
  0x72,
  0x3B
  );

typedef struct _EFI_FILE_PROTOCOL EFI_FILE_PROTOCOL;

typedef EFI_STATUS                (EFIAPI* EFI_FILE_OPEN)(
    IN  EFI_FILE_PROTOCOL*  This,
    OUT EFI_FILE_PROTOCOL** NewHandle,
    IN  CHAR16*             FileName,
    IN  UINT64              OpenMode,
    IN  UINT64              Attributes
    );

typedef EFI_STATUS (EFIAPI* EFI_FILE_CLOSE)(
    IN EFI_FILE_PROTOCOL* This
    );

typedef EFI_STATUS (EFIAPI* EFI_FILE_READ)(
    IN     EFI_FILE_PROTOCOL* This,
    IN OUT UINTN*             BufferSize,
    OUT    VOID*              Buffer
    );

typedef EFI_STATUS (EFIAPI* EFI_FILE_GET_INFO)(
    IN     EFI_FILE_PROTOCOL* This,
    IN     EFI_GUID*          InformationType,
    IN OUT UINTN*             BufferSize,
    OUT    VOID*              Buffer
    );

struct _EFI_FILE_PROTOCOL {
    UINT64            Revision;
    EFI_FILE_OPEN     Open;
    EFI_FILE_CLOSE    Close;
    VOID*             Delete;
    EFI_FILE_READ     Read;
    VOID*             Write;
    VOID*             GetPosition;
    VOID*             SetPosition;
    EFI_FILE_GET_INFO GetInfo;
    VOID*             SetInfo;
    VOID*             Flush;
};

typedef struct _EFI_FILE_INFO {
    UINT64   Size;
    UINT64   FileSize;
    UINT64   PhysicalSize;
    EFI_TIME CreateTime;
    EFI_TIME LastAccessTime;
    EFI_TIME ModificationTime;
    UINT64   Attribute;
    CHAR16   FileName[1];
} EFI_FILE_INFO;

typedef struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;

typedef EFI_STATUS                              (EFIAPI* EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_OPEN_VOLUME)(
    IN  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* This,
    OUT EFI_FILE_PROTOCOL**              Root
    );

struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL {
    UINT64                                      Revision;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_OPEN_VOLUME OpenVolume;
};

// ------------------------------------------------- Graphics Output Protocol

DEFINE_GUID (
  EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID,
  0x9042A9DE,
  0x23DC,
  0x4A38,
  0x96,
  0xFB,
  0x7A,
  0xDE,
  0xD0,
  0x80,
  0x51,
  0x6A
  );

typedef enum _EFI_GRAPHICS_PIXEL_FORMAT {
    PixelRedGreenBlueReserved8BitPerColor = 0,
    PixelBlueGreenRedReserved8BitPerColor = 1,
    PixelBitMask                          = 2,
    PixelBltOnly                          = 3,
    PixelFormatMax                        = 4
} EFI_GRAPHICS_PIXEL_FORMAT;

typedef struct _EFI_PIXEL_BITMASK {
    UINT32 RedMask;
    UINT32 GreenMask;
    UINT32 BlueMask;
    UINT32 ReservedMask;
} EFI_PIXEL_BITMASK;

typedef struct _EFI_GRAPHICS_OUTPUT_MODE_INFORMATION {
    UINT32                    Version;
    UINT32                    HorizontalResolution;
    UINT32                    VerticalResolution;
    EFI_GRAPHICS_PIXEL_FORMAT PixelFormat;
    EFI_PIXEL_BITMASK         PixelInformation;
    UINT32                    PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

typedef struct _EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE {
    UINT32                                MaxMode;
    UINT32                                Mode;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION* Info;
    UINTN                                 SizeOfInfo;
    EFI_PHYSICAL_ADDRESS                  FrameBufferBase;
    UINTN                                 FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct _EFI_GRAPHICS_OUTPUT_PROTOCOL EFI_GRAPHICS_OUTPUT_PROTOCOL;

typedef EFI_STATUS                           (EFIAPI* EFI_GRAPHICS_OUTPUT_PROTOCOL_QUERY_MODE)(
    IN  EFI_GRAPHICS_OUTPUT_PROTOCOL*          This,
    IN  UINT32                                 ModeNumber,
    OUT UINTN*                                 SizeOfInfo,
    OUT EFI_GRAPHICS_OUTPUT_MODE_INFORMATION** Info
    );

typedef EFI_STATUS (EFIAPI* EFI_GRAPHICS_OUTPUT_PROTOCOL_SET_MODE)(
    IN EFI_GRAPHICS_OUTPUT_PROTOCOL* This,
    IN UINT32                        ModeNumber
    );

struct _EFI_GRAPHICS_OUTPUT_PROTOCOL {
    EFI_GRAPHICS_OUTPUT_PROTOCOL_QUERY_MODE QueryMode;
    EFI_GRAPHICS_OUTPUT_PROTOCOL_SET_MODE   SetMode;
    VOID*                                   Blt;
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE*      Mode;
};

// ----------------------------------------------------------------- ACPI GUIDs

DEFINE_GUID (
  EFI_ACPI_20_TABLE_GUID,
  0x8868E871,
  0xE4F1,
  0x11D3,
  0xBC,
  0x22,
  0x00,
  0x80,
  0xC7,
  0x3C,
  0x88,
  0x81
  );

DEFINE_GUID (
  ACPI_TABLE_GUID,
  0xEB9D2D30,
  0x2D88,
  0x11D3,
  0x9A,
  0x16,
  0x00,
  0x90,
  0x27,
  0x3F,
  0xC1,
  0x4D
  );

EXTERN_C_END
