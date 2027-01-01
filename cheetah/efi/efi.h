// The few UEFI definitions the loader needs (no EDK2).
// Layouts follow the UEFI 2.x / EFI 1.10 specs; MS x64 ABI via -target x86_64-unknown-windows.
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef uint64_t UINTN;
typedef uint64_t EFI_STATUS;
typedef void *EFI_HANDLE;
typedef void *EFI_EVENT;
typedef uint16_t CHAR16;

#define EFI_SUCCESS 0
#define EFIERR(a) (0x8000000000000000ULL | (a))
#define EFI_NOT_FOUND EFIERR(14)
#define EFI_ERROR(s) (((int64_t)(s)) < 0)

typedef struct { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; } EFI_GUID;

typedef struct {
    uint64_t Signature;
    uint32_t Revision, HeaderSize, CRC32, Reserved;
} EFI_TABLE_HEADER;

// ---- Text I/O ----
typedef struct { uint16_t ScanCode; CHAR16 UnicodeChar; } EFI_INPUT_KEY;
typedef struct EFI_SIMPLE_TEXT_INPUT {
    EFI_STATUS (*Reset)(struct EFI_SIMPLE_TEXT_INPUT *, uint8_t);
    EFI_STATUS (*ReadKeyStroke)(struct EFI_SIMPLE_TEXT_INPUT *, EFI_INPUT_KEY *);
    EFI_EVENT WaitForKey;
} EFI_SIMPLE_TEXT_INPUT;

typedef struct EFI_SIMPLE_TEXT_OUTPUT {
    EFI_STATUS (*Reset)(struct EFI_SIMPLE_TEXT_OUTPUT *, uint8_t);
    EFI_STATUS (*OutputString)(struct EFI_SIMPLE_TEXT_OUTPUT *, const CHAR16 *);
    void *TestString, *QueryMode, *SetMode, *SetAttribute;
    EFI_STATUS (*ClearScreen)(struct EFI_SIMPLE_TEXT_OUTPUT *);
    void *SetCursorPosition, *EnableCursor, *Mode;
} EFI_SIMPLE_TEXT_OUTPUT;

// ---- Boot services ----
typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *RaiseTPL, *RestoreTPL;
    EFI_STATUS (*AllocatePages)(uint32_t Type, uint32_t MemType, UINTN Pages, uint64_t *Memory);
    void *FreePages, *GetMemoryMap;
    EFI_STATUS (*AllocatePool)(uint32_t PoolType, UINTN Size, void **Buffer);
    EFI_STATUS (*FreePool)(void *);
    EFI_STATUS (*CreateEvent)(uint32_t Type, UINTN Tpl, void *Fn, void *Ctx, EFI_EVENT *Ev);
    EFI_STATUS (*SetTimer)(EFI_EVENT Ev, uint32_t Type, uint64_t Trigger100ns);
    EFI_STATUS (*WaitForEvent)(UINTN N, EFI_EVENT *Events, UINTN *Index);
    void *SignalEvent, *CloseEvent;
    EFI_STATUS (*CheckEvent)(EFI_EVENT Ev);
    void *InstallProtocolInterface, *ReinstallProtocolInterface, *UninstallProtocolInterface;
    EFI_STATUS (*HandleProtocol)(EFI_HANDLE, EFI_GUID *, void **);
    void *Reserved, *RegisterProtocolNotify, *LocateHandle, *LocateDevicePath, *InstallConfigurationTable;
    void *LoadImage, *StartImage, *Exit, *UnloadImage, *ExitBootServices;
    void *GetNextMonotonicCount;
    EFI_STATUS (*Stall)(UINTN Microseconds);
    EFI_STATUS (*SetWatchdogTimer)(UINTN, uint64_t, UINTN, CHAR16 *);
    EFI_STATUS (*ConnectController)(EFI_HANDLE Controller, EFI_HANDLE *Drivers, void *RemainingPath, uint8_t Recursive);
    EFI_STATUS (*DisconnectController)(EFI_HANDLE Controller, EFI_HANDLE Driver, EFI_HANDLE Child);
    EFI_STATUS (*OpenProtocol)(EFI_HANDLE, EFI_GUID *, void **, EFI_HANDLE Agent, EFI_HANDLE Controller, uint32_t Attributes);
    void *CloseProtocol, *OpenProtocolInformation;
    EFI_STATUS (*ProtocolsPerHandle)(EFI_HANDLE, EFI_GUID ***Protocols, UINTN *Count);
    EFI_STATUS (*LocateHandleBuffer)(uint32_t SearchType, EFI_GUID *Proto, void *Key, UINTN *N, EFI_HANDLE **Buf);
    EFI_STATUS (*LocateProtocol)(EFI_GUID *, void *Registration, void **Interface);
} EFI_BOOT_SERVICES;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor;
    uint32_t FirmwareRevision;
    EFI_HANDLE ConsoleInHandle;
    EFI_SIMPLE_TEXT_INPUT *ConIn;
    EFI_HANDLE ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT *ConOut;
    EFI_HANDLE StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT *StdErr;
    struct EFI_RUNTIME_SERVICES_ *RuntimeServices;
    EFI_BOOT_SERVICES *BootServices;
    UINTN NumberOfTableEntries;
    void *ConfigurationTable;
} EFI_SYSTEM_TABLE;

#define EfiLoaderData 2

// ---- Graphics Output Protocol ----
typedef struct { uint8_t Blue, Green, Red, Reserved; } EFI_GOP_PIXEL;
typedef struct {
    uint32_t Version, HorizontalResolution, VerticalResolution;
    uint32_t PixelFormat;
    uint32_t PixelInformation[4];
    uint32_t PixelsPerScanLine;
} EFI_GOP_MODE_INFO;
typedef struct {
    uint32_t MaxMode, Mode;
    EFI_GOP_MODE_INFO *Info;
    UINTN SizeOfInfo;
    uint64_t FrameBufferBase;
    UINTN FrameBufferSize;
} EFI_GOP_MODE;
typedef struct EFI_GOP {
    EFI_STATUS (*QueryMode)(struct EFI_GOP *, uint32_t, UINTN *, EFI_GOP_MODE_INFO **);
    EFI_STATUS (*SetMode)(struct EFI_GOP *, uint32_t);
    EFI_STATUS (*Blt)(struct EFI_GOP *, EFI_GOP_PIXEL *, uint32_t Op,
                      UINTN SrcX, UINTN SrcY, UINTN DstX, UINTN DstY,
                      UINTN W, UINTN H, UINTN Delta);
    EFI_GOP_MODE *Mode;
} EFI_GOP;
#define EfiBltVideoFill 0

// ---- Universal Graphics Adapter: what came before the Graphics Output Protocol (Macs up to early 2008) ----
typedef struct EFI_UGA {
    EFI_STATUS (*GetMode)(struct EFI_UGA *, uint32_t *W, uint32_t *H, uint32_t *Depth, uint32_t *Hz);
    EFI_STATUS (*SetMode)(struct EFI_UGA *, uint32_t W, uint32_t H, uint32_t Depth, uint32_t Hz);
    EFI_STATUS (*Blt)(struct EFI_UGA *, EFI_GOP_PIXEL *, uint32_t Op, UINTN SrcX, UINTN SrcY, UINTN DstX, UINTN DstY, UINTN W, UINTN H, UINTN Delta);
} EFI_UGA;
// Apple's own: where the picture is in memory, which UGA doesn't say
typedef struct APPLE_FB_INFO {
    EFI_STATUS (*GetInfo)(struct APPLE_FB_INFO *, uint64_t *Base, uint32_t *Size, uint32_t *RowBytes, uint32_t *W, uint32_t *H, uint32_t *Depth);
} APPLE_FB_INFO;
#define EfiBltBufferToVideo 2

// ---- Loaded image / file system ----
typedef struct {
    uint32_t Revision;
    EFI_HANDLE ParentHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    EFI_HANDLE DeviceHandle;
    void *FilePath, *Reserved;
    uint32_t LoadOptionsSize;
    void *LoadOptions, *ImageBase;
    uint64_t ImageSize;
    uint32_t ImageCodeType, ImageDataType;
    void *Unload;
} EFI_LOADED_IMAGE;

typedef struct EFI_FILE {
    uint64_t Revision;
    EFI_STATUS (*Open)(struct EFI_FILE *, struct EFI_FILE **, const CHAR16 *, uint64_t Mode, uint64_t Attr);
    EFI_STATUS (*Close)(struct EFI_FILE *);
    EFI_STATUS (*Delete)(struct EFI_FILE *);
    EFI_STATUS (*Read)(struct EFI_FILE *, UINTN *, void *);
    EFI_STATUS (*Write)(struct EFI_FILE *, UINTN *, void *);
    void *GetPosition;
    EFI_STATUS (*SetPosition)(struct EFI_FILE *, uint64_t);
    void *GetInfo, *SetInfo;
    EFI_STATUS (*Flush)(struct EFI_FILE *);
} EFI_FILE;
#define EFI_FILE_MODE_READ 1
#define EFI_FILE_MODE_RW_CREATE 0x8000000000000003ULL

// ---- Block I/O ----
typedef struct {
    uint32_t MediaId;
    uint8_t RemovableMedia, MediaPresent, LogicalPartition, ReadOnly, WriteCaching;
    uint32_t BlockSize, IoAlign;
    uint64_t LastBlock;
} EFI_BLOCK_IO_MEDIA;
typedef struct EFI_BLOCK_IO {
    uint64_t Revision;
    EFI_BLOCK_IO_MEDIA *Media;
    void *Reset;
    EFI_STATUS (*ReadBlocks)(struct EFI_BLOCK_IO *, uint32_t MediaId, uint64_t Lba, UINTN Size, void *Buf);
    EFI_STATUS (*WriteBlocks)(struct EFI_BLOCK_IO *, uint32_t MediaId, uint64_t Lba, UINTN Size, void *Buf);
    EFI_STATUS (*FlushBlocks)(struct EFI_BLOCK_IO *);
} EFI_BLOCK_IO;

// ---- pointer / extended keyboard ----
typedef struct { int32_t RelX, RelY, RelZ; uint8_t Left, Right; } EFI_POINTER_STATE;
typedef struct { uint64_t ResX, ResY, ResZ; uint8_t Left, Right; } EFI_POINTER_MODE;
typedef struct EFI_SIMPLE_POINTER {
    void *Reset;
    EFI_STATUS (*GetState)(struct EFI_SIMPLE_POINTER *, EFI_POINTER_STATE *);
    EFI_EVENT WaitForInput;
    EFI_POINTER_MODE *Mode;
} EFI_SIMPLE_POINTER;

typedef struct { EFI_INPUT_KEY Key; uint32_t ShiftState; uint8_t ToggleState; } EFI_KEY_DATA;
typedef struct EFI_TEXT_INPUT_EX {
    void *Reset;
    EFI_STATUS (*ReadKeyStrokeEx)(struct EFI_TEXT_INPUT_EX *, EFI_KEY_DATA *);
    EFI_EVENT WaitForKeyEx;
} EFI_TEXT_INPUT_EX;

// ---- runtime services (time) ----
typedef struct { uint16_t Year; uint8_t Month, Day, Hour, Minute, Second, Pad1; uint32_t Nanosecond; int16_t TimeZone; uint8_t Daylight, Pad2; } EFI_TIME;
typedef struct EFI_RUNTIME_SERVICES_ {
    EFI_TABLE_HEADER Hdr;
    EFI_STATUS (*GetTime)(EFI_TIME *, void *Caps);
} EFI_RUNTIME_SERVICES;

#define EVT_TIMER 0x80000000u
#define TimerPeriodic 1
#define ByProtocol 2

typedef struct EFI_SIMPLE_FS {
    uint64_t Revision;
    EFI_STATUS (*OpenVolume)(struct EFI_SIMPLE_FS *, EFI_FILE **);
} EFI_SIMPLE_FS;

// ---- PCI I/O ----
typedef struct { EFI_STATUS (*Read)(void *, uint32_t W, ...); EFI_STATUS (*Write)(void *, uint32_t W, ...); } EFI_PCI_IO_ACCESS;
typedef struct EFI_PCI_IO {
    void *PollMem, *PollIo;
    EFI_STATUS (*MemRead)(struct EFI_PCI_IO *, uint32_t Width, uint8_t Bar, uint64_t Off, UINTN Count, void *Buf);
    EFI_STATUS (*MemWrite)(struct EFI_PCI_IO *, uint32_t Width, uint8_t Bar, uint64_t Off, UINTN Count, void *Buf);
    void *IoRead, *IoWrite;
    EFI_STATUS (*PciRead)(struct EFI_PCI_IO *, uint32_t Width, uint32_t Off, UINTN Count, void *Buf);
    EFI_STATUS (*PciWrite)(struct EFI_PCI_IO *, uint32_t Width, uint32_t Off, UINTN Count, void *Buf);
    void *CopyMem, *Map, *Unmap, *AllocateBuffer, *FreeBuffer, *Flush;
    EFI_STATUS (*GetLocation)(struct EFI_PCI_IO *, UINTN *Seg, UINTN *Bus, UINTN *Dev, UINTN *Fn);
    EFI_STATUS (*Attributes)(struct EFI_PCI_IO *, uint32_t Op, uint64_t Attr, uint64_t *Result);
} EFI_PCI_IO;
#define PCI_W8 0
#define PCI_W16 1
#define PCI_W32 2
#define PCI_ATTR_ENABLE 2
#define PCI_ATTR_MEMORY 0x0200
#define PCI_ATTR_BUS_MASTER 0x0400
#define AllocateMaxAddress 1
#define EfiBootServicesData 4

// ---- Simple Network Protocol ----
typedef struct {
    uint32_t State, HwAddressSize, MediaHeaderSize, MaxPacketSize, NvRamSize, NvRamAccessSize;
    uint32_t ReceiveFilterMask, ReceiveFilterSetting, MaxMCastFilterCount, MCastFilterCount;
    uint8_t MCastFilter[16][32];
    uint8_t CurrentAddress[32], BroadcastAddress[32], PermanentAddress[32];
    uint8_t IfType, MacAddressChangeable, MultipleTxSupported, MediaPresentSupported, MediaPresent;
} EFI_SNP_MODE;
typedef struct EFI_SNP {
    uint64_t Revision;
    EFI_STATUS (*Start)(struct EFI_SNP *);
    EFI_STATUS (*Stop)(struct EFI_SNP *);
    EFI_STATUS (*Initialize)(struct EFI_SNP *, UINTN ExtraRx, UINTN ExtraTx);
    void *Reset, *Shutdown;
    EFI_STATUS (*ReceiveFilters)(struct EFI_SNP *, uint32_t Enable, uint32_t Disable, uint8_t ResetMCast, UINTN Count, void *Filter);
    void *StationAddress, *Statistics, *MCastIpToMac, *NvData;
    EFI_STATUS (*GetStatus)(struct EFI_SNP *, uint32_t *Int, void **TxBuf);
    EFI_STATUS (*Transmit)(struct EFI_SNP *, UINTN HeaderSize, UINTN Size, void *Buf, void *Src, void *Dst, uint16_t *Proto);
    EFI_STATUS (*Receive)(struct EFI_SNP *, UINTN *HeaderSize, UINTN *Size, void *Buf, void *Src, void *Dst, uint16_t *Proto);
    EFI_EVENT WaitForPacket;
    EFI_SNP_MODE *Mode;
} EFI_SNP;
#define EFI_NOT_READY EFIERR(6)

// ---- USB I/O ----
#pragma pack(push, 1)
typedef struct { uint8_t RequestType, Request; uint16_t Value, Index, Length; } EFI_USB_DEVICE_REQUEST;
typedef struct { uint8_t Length, DescriptorType; uint16_t BcdUSB; uint8_t DeviceClass, DeviceSubClass, DeviceProtocol, MaxPacketSize0;
                 uint16_t IdVendor, IdProduct, BcdDevice; uint8_t StrManufacturer, StrProduct, StrSerialNumber, NumConfigurations; } EFI_USB_DEVICE_DESCRIPTOR;
typedef struct { uint8_t Length, DescriptorType, InterfaceNumber, AlternateSetting, NumEndpoints, InterfaceClass, InterfaceSubClass,
                 InterfaceProtocol, Interface; } EFI_USB_INTERFACE_DESCRIPTOR;
typedef struct { uint8_t Length, DescriptorType, EndpointAddress, Attributes; uint16_t MaxPacketSize; uint8_t Interval; } EFI_USB_ENDPOINT_DESCRIPTOR;
#pragma pack(pop)
typedef struct EFI_USB_IO {
    EFI_STATUS (*ControlTransfer)(struct EFI_USB_IO *, EFI_USB_DEVICE_REQUEST *, uint32_t Direction, uint32_t TimeoutMs, void *Data, UINTN Len, uint32_t *Status);
    EFI_STATUS (*BulkTransfer)(struct EFI_USB_IO *, uint8_t Ep, void *Data, UINTN *Len, UINTN TimeoutMs, uint32_t *Status);
    EFI_STATUS (*AsyncInterruptTransfer)(struct EFI_USB_IO *, uint8_t Ep, uint8_t IsNew, UINTN PollMs, UINTN Len,
                                         EFI_STATUS (*Cb)(void *Data, UINTN Len, void *Ctx, uint32_t Status), void *Ctx);
    EFI_STATUS (*SyncInterruptTransfer)(struct EFI_USB_IO *, uint8_t Ep, void *Data, UINTN *Len, UINTN TimeoutMs, uint32_t *Status);
    void *IsochronousTransfer, *AsyncIsochronousTransfer;
    EFI_STATUS (*GetDeviceDescriptor)(struct EFI_USB_IO *, EFI_USB_DEVICE_DESCRIPTOR *);
    void *GetConfigDescriptor;
    EFI_STATUS (*GetInterfaceDescriptor)(struct EFI_USB_IO *, EFI_USB_INTERFACE_DESCRIPTOR *);
    EFI_STATUS (*GetEndpointDescriptor)(struct EFI_USB_IO *, uint8_t Index, EFI_USB_ENDPOINT_DESCRIPTOR *);
    void *GetStringDescriptor, *GetSupportedLanguages;
    EFI_STATUS (*PortReset)(struct EFI_USB_IO *);
} EFI_USB_IO;
#define USB_DATA_IN 0
#define USB_DATA_OUT 1
#define USB_NO_DATA 2

// ---- Apple / Intel EFI 1.x console control (Macs only show ConOut text in Text mode) ----
typedef struct EFI_CONSOLE_CONTROL {
    EFI_STATUS (*GetMode)(struct EFI_CONSOLE_CONTROL *, uint32_t *Mode, uint8_t *GopUgaExists, uint8_t *StdInLocked);
    EFI_STATUS (*SetMode)(struct EFI_CONSOLE_CONTROL *, uint32_t Mode);
} EFI_CONSOLE_CONTROL;
#define CONSOLE_TEXT 0
#define CONSOLE_GRAPHICS 1
