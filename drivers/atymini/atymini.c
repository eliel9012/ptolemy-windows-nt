/* Video miniport for the ATI Rage 128 (iMac G3 of 2000) and Radeon (Ptolemy) under maciNTosh.
 * The firmware has set the mode; this driver finds the card behind its frame buffer and maps the buffer and the
 * registers for the display driver (../atydisp). One mode: the firmware's. */
#include "ntppc.h"
#include "aty.h"

typedef struct {
    ULONG IoControlCode;
    struct {
        ULONG Status, Information;
    } *StatusBlock;
    void *InputBuffer;
    ULONG InputBufferLength;
    void *OutputBuffer;
    ULONG OutputBufferLength;
} VIDEO_REQUEST_PACKET;
typedef struct {
    ULONG Length, SystemIoBusNumber, AdapterInterfaceType, BusInterruptLevel, BusInterruptVector, InterruptMode;
    ULONG NumEmulatorAccessEntries, EmulatorAccessEntries, EmulatorAccessEntriesContext;
    ULONG VdmPhysicalVideoMemory[3], HardwareStateSize; /* the rest is optional */
} VIDEO_PORT_CONFIG_INFO;
typedef struct {
    ULONG HwInitDataSize, AdapterInterfaceType;
    ULONG (*HwFindAdapter)(void *, void *, WCHAR *, VIDEO_PORT_CONFIG_INFO *, UCHAR *again);
    BOOLEAN (*HwInitialize)(void *);
    void *HwInterrupt;
    BOOLEAN (*HwStartIO)(void *, VIDEO_REQUEST_PACKET *);
    ULONG HwDeviceExtensionSize, StartingDeviceNumber;
    BOOLEAN (*HwResetHw)(void *, ULONG columns, ULONG rows);
    void *HwTimer;
} VIDEO_HW_INITIALIZATION_DATA;
typedef struct {
    ULONG Length, ModeIndex, Width, Height, Stride, Planes, BitsPerPlane, Frequency, XMillimeter, YMillimeter;
    ULONG RedBits, GreenBits, BlueBits, RedMask, GreenMask, BlueMask, AttributeFlags, VideoMemoryWidth, VideoMemoryHeight,
        DriverAttributes;
} VIDEO_MODE_INFORMATION;
_Static_assert(sizeof(VIDEO_HW_INITIALIZATION_DATA) == 40 && sizeof(VIDEO_MODE_INFORMATION) == 80, "video port");
#define VideoPortInitialize (*__imp_VideoPortInitialize)
NTIMPORT(ULONG, VideoPortInitialize, (void *, void *, VIDEO_HW_INITIALIZATION_DATA *, void *));
#define VideoPortSetRegistryParameters (*__imp_VideoPortSetRegistryParameters)
NTIMPORT(ULONG, VideoPortSetRegistryParameters, (void *, const WCHAR *name, const void *data, ULONG length));

enum { NO_ERROR, ERROR_INVALID_FUNCTION, ERROR_DEV_NOT_EXIST = 55, ERROR_INVALID_PARAMETER = 87, ERROR_INSUFFICIENT_BUFFER = 122 };
enum {
    QUERY_AVAIL_MODES = 0x230400, QUERY_NUM_AVAIL_MODES = 0x230404, QUERY_CURRENT_MODE = 0x230408,
    SET_CURRENT_MODE = 0x23040c, RESET_DEVICE = 0x230410
};
typedef struct {
    ATY_INFO info;
} CARD;
/* The firmware's frame buffer, as maciNTosh's arcunin leaves it (the first of its run-time pointers, whose
 * table the ARC system block names at 0x3c). */
typedef struct {
    ULONG address, length, width, height, stride;
} RUNTIME_FRAME_BUFFER;

static BOOLEAN is_rage128(ULONG id) {
    ULONG family = id >> 8, model = id & 255;
    return id == 0x4c45 || id == 0x4c46 || id == 0x4d46 || id == 0x4d4c || /* Mobility */
           (family == 0x50 && model >= 0x41 && model <= 0x58) ||          /* Pro */
           (family == 0x52 && model >= 0x45 && model <= 0x4c) || (family == 0x53 && model >= 0x45 && model <= 0x4e) ||
           (family == 0x54 && model >= 0x46 && model <= 0x55); /* Pro Ultra */
}

static ULONG find(void *extension, void *context, WCHAR *arguments, VIDEO_PORT_CONFIG_INFO *config, UCHAR *again) {
    static const WCHAR rage[] = L"ATI Rage 128", radeon[] = L"ATI Radeon";
    static BOOLEAN found; /* the port driver asks once for each bus; the search covers them all */
    CARD *card = extension;
    ATY_INFO *a = &card->info;
    ULONG pci[16], bus, slot, base = 0;
    if (config->Length < __builtin_offsetof(VIDEO_PORT_CONFIG_INFO, HardwareStateSize))
        return ERROR_INVALID_PARAMETER;
    if (found || *(ULONG *)0x80004004 < 64)
        return ERROR_DEV_NOT_EXIST;
    RUNTIME_FRAME_BUFFER *const *pointers = *(RUNTIME_FRAME_BUFFER ***)0x8000403c;
    if ((ULONG)pointers >> 28 != 8 || (ULONG)*pointers >> 28 != 8)
        return ERROR_DEV_NOT_EXIST;
    const RUNTIME_FRAME_BUFFER *fb = *pointers;
    for (bus = 0; bus < 4 && !base; bus++)
        for (slot = 0; slot < 32; slot++) {
            if (HalGetBusData(PCIConfiguration, bus, slot, pci, sizeof pci) < sizeof pci || (USHORT)pci[0] != 0x1002 ||
                pci[2] >> 24 != 3)
                continue;
            base = pci[4] & ~15u;
            if (base && (pci[6] & ~15u) && fb->address >= base && fb->address - base < 0x8000000)
                break;
            base = 0;
        }
    /* The cursor's words are swapped in pairs like pixels, so the screen must begin on a pair; it does. */
    if (!base || fb->address & 7 || fb->stride & 63 || fb->stride < fb->width * 4)
        return ERROR_DEV_NOT_EXIST;
    a->size = sizeof *a;
    a->rage128 = is_rage128(pci[0] >> 16);
    a->width = fb->width;
    a->height = fb->height;
    a->stride = fb->stride;
    a->screen_offset = fb->address - base;
    a->cursor_offset = (a->screen_offset + a->stride * a->height + 4095) & ~4095u;
    a->registers = (*__imp_MmMapIoSpace)(pci[6] & ~15u, 0, 0x4000, FALSE);
    a->screen = (*__imp_MmMapIoSpace)(fb->address, 0, a->cursor_offset + 1024 - a->screen_offset, FALSE);
    if (!a->registers || !a->screen)
        return ERROR_DEV_NOT_EXIST;
    a->engine_base = a->rage128 ? 0 : device_read32(a->registers, RADEON_MC_FB_LOCATION) << 16;
    config->NumEmulatorAccessEntries = config->EmulatorAccessEntries = config->EmulatorAccessEntriesContext = 0;
    config->VdmPhysicalVideoMemory[0] = config->VdmPhysicalVideoMemory[1] = config->VdmPhysicalVideoMemory[2] = 0;
    config->HardwareStateSize = 0;
    ULONG memory = device_read32(a->registers, 0xf8) & 0x1fffffff; /* CONFIG_MEMSIZE */
    if (a->rage128)
        VideoPortSetRegistryParameters(card, L"HardwareInformation.ChipType", rage, sizeof rage);
    else
        VideoPortSetRegistryParameters(card, L"HardwareInformation.ChipType", radeon, sizeof radeon);
    VideoPortSetRegistryParameters(card, L"HardwareInformation.MemorySize", &memory, sizeof memory);
    *again = FALSE;
    found = TRUE;
    return NO_ERROR;
}

static BOOLEAN initialize(void *extension) {
    return TRUE;
}

/* The system takes the screen back (a stop error): the picture is where the firmware left it, only the cursor goes. */
static BOOLEAN reset(void *extension, ULONG columns, ULONG rows) {
    CARD *card = extension;
    if (card->info.registers)
        device_write32(card->info.registers, CRTC_GEN_CNTL,
                       device_read32(card->info.registers, CRTC_GEN_CNTL) & ~CRTC_CUR_EN);
    return TRUE;
}

static ULONG request(CARD *card, VIDEO_REQUEST_PACKET *r) {
    const ATY_INFO *a = &card->info;
    ULONG *out = r->OutputBuffer;
    ULONG need = r->IoControlCode == IOCTL_ATY_INFO          ? sizeof *a
                 : r->IoControlCode == QUERY_NUM_AVAIL_MODES ? 8
                 : r->IoControlCode == QUERY_AVAIL_MODES || r->IoControlCode == QUERY_CURRENT_MODE
                         ? sizeof(VIDEO_MODE_INFORMATION)
                         : 0;
    if (r->OutputBufferLength < need)
        return ERROR_INSUFFICIENT_BUFFER;
    switch (r->IoControlCode) {
    case IOCTL_ATY_INFO:
        *(ATY_INFO *)out = *a;
        break;
    case QUERY_NUM_AVAIL_MODES:
        out[0] = 1;
        out[1] = sizeof(VIDEO_MODE_INFORMATION);
        break;
    case QUERY_AVAIL_MODES:
    case QUERY_CURRENT_MODE:
        *(VIDEO_MODE_INFORMATION *)out = (VIDEO_MODE_INFORMATION){
                .Length = sizeof(VIDEO_MODE_INFORMATION), .Width = a->width, .Height = a->height, .Stride = a->stride,
                .Planes = 1, .BitsPerPlane = 32, .Frequency = 60, .XMillimeter = 320, .YMillimeter = 240, .RedBits = 8,
                .GreenBits = 8, .BlueBits = 8, .RedMask = 0xff0000, .GreenMask = 0xff00, .BlueMask = 0xff,
                .AttributeFlags = 2, /* graphics */ .VideoMemoryWidth = a->width, .VideoMemoryHeight = a->height};
        break;
    case SET_CURRENT_MODE:
        if (r->InputBufferLength < 4)
            return ERROR_INSUFFICIENT_BUFFER;
        return *(ULONG *)r->InputBuffer & 0x3fffffff ? ERROR_INVALID_PARAMETER : NO_ERROR;
    case RESET_DEVICE:
        reset(card, 0, 0);
        break;
    default:
        return ERROR_INVALID_FUNCTION;
    }
    r->StatusBlock->Information = need;
    return NO_ERROR;
}
static BOOLEAN start_io(void *extension, VIDEO_REQUEST_PACKET *r) {
    r->StatusBlock->Status = request(extension, r);
    return TRUE;
}

NTSTATUS DriverEntry(DRIVER_OBJECT *driver, UNICODE_STRING *path) {
    VIDEO_HW_INITIALIZATION_DATA d = {.HwInitDataSize = sizeof d, .HwFindAdapter = find, .HwInitialize = initialize,
                                      .HwStartIO = start_io, .HwDeviceExtensionSize = sizeof(CARD), .HwResetHw = reset};
    /* The port driver looks for cards only on buses that the firmware's hardware tree names, and maciNTosh's names no PCI
     * bus. This type is the one that offrmbuf, NT's own driver for such machines, asks for. */
    d.AdapterInterfaceType = 6;
    return (NTSTATUS)VideoPortInitialize(driver, path, &d, NULL);
}
