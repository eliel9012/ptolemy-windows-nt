/* The part of the Windows NT 4.0 kernel interface that our PowerPC drivers use, written from its documented layout.
 *
 * Calling convention (checked in ntoskrnl.exe 1381): function pointers are descriptors {code, TOC}; arguments in
 * r3-r10; a 64-bit argument starts at an odd register (r3, r5, r7, r9), which GCC's AIX ABI does not do. Functions
 * with such an argument are declared here with its padding and its two halves. */
#ifndef NTPPC_H
#define NTPPC_H

typedef unsigned char UCHAR, BOOLEAN;
typedef unsigned short USHORT, WCHAR;
typedef signed int LONG, NTSTATUS;
typedef unsigned int ULONG;
typedef union {
    struct {
        ULONG LowPart;
        LONG HighPart;
    };
    long long QuadPart;
} LARGE_INTEGER;
typedef struct {
    USHORT Length, MaximumLength;
    WCHAR *Buffer;
} UNICODE_STRING;
typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink, *Blink;
} LIST_ENTRY;

#define NULL ((void *)0)
#define FALSE 0
#define TRUE 1
#define STATUS_SUCCESS 0
#define STATUS_TIMEOUT 0x102
#define STATUS_PENDING 0x103
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BB)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xC0000010)
#define STATUS_NO_SUCH_DEVICE ((NTSTATUS)0xC000000E)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011)
#define STATUS_CANCELLED ((NTSTATUS)0xC0000120)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001)
#define NT_SUCCESS(s) ((s) >= 0)

typedef struct {
    UCHAR Type, Absolute, Size, Inserted;
    LONG SignalState;
    LIST_ENTRY WaitListHead;
} DISPATCHER_HEADER;
typedef struct {
    DISPATCHER_HEADER Header;
} KEVENT;
typedef struct _KDPC KDPC;
typedef void KDEFERRED_ROUTINE(KDPC *dpc, void *context, void *argument1, void *argument2);
struct _KDPC {
    USHORT Type;
    UCHAR Number, Importance;
    LIST_ENTRY DpcListEntry;
    KDEFERRED_ROUTINE *DeferredRoutine;
    void *DeferredContext, *SystemArgument1, *SystemArgument2;
    ULONG *Lock;
};
typedef struct {
    DISPATCHER_HEADER Header;
    LARGE_INTEGER DueTime;
    LIST_ENTRY TimerListEntry;
    KDPC *Dpc;
    LONG Period;
} KTIMER;

typedef struct _DEVICE_OBJECT DEVICE_OBJECT;
typedef struct _DRIVER_OBJECT DRIVER_OBJECT;
typedef struct _IRP IRP;
struct _DEVICE_OBJECT {
    USHORT Type, Size;
    LONG ReferenceCount;
    DRIVER_OBJECT *DriverObject;
    DEVICE_OBJECT *NextDevice, *AttachedDevice;
    IRP *CurrentIrp;
    void *Timer;
    ULONG Flags, Characteristics;
    void *Vpb, *DeviceExtension;
    /* The rest belongs to the I/O manager. */
};
struct _DRIVER_OBJECT {
    USHORT Type, Size;
    DEVICE_OBJECT *DeviceObject;
    ULONG Flags;
    void *DriverStart;
    ULONG DriverSize;
    void *DriverSection, *DriverExtension;
    UNICODE_STRING DriverName;
    UNICODE_STRING *HardwareDatabase;
    void *FastIoDispatch;
    NTSTATUS (*DriverInit)(DRIVER_OBJECT *, UNICODE_STRING *);
    void (*DriverStartIo)(DEVICE_OBJECT *, IRP *);
    void (*DriverUnload)(DRIVER_OBJECT *);
    NTSTATUS (*MajorFunction[28])(DEVICE_OBJECT *, IRP *);
};
typedef struct {
    void *Next;
    short Size, MdlFlags;
    void *Process, *MappedSystemVa, *StartVa;
    ULONG ByteCount, ByteOffset;
} MDL;
typedef struct {
    UCHAR MajorFunction, MinorFunction, Flags, Control;
    union {
        struct {
            struct {
                void *SecurityQos, *AccessState;
                ULONG DesiredAccess;
            } *SecurityContext;
        } Create;
        struct {
            ULONG Length, Key;
        } Write;
        struct {
            ULONG OutputBufferLength, InputBufferLength, IoControlCode;
        } DeviceIoControl;
        ULONG Argument[4];
    } Parameters;
    DEVICE_OBJECT *DeviceObject;
    void *FileObject, *CompletionRoutine, *Context;
} IO_STACK_LOCATION;
struct _IRP {
    USHORT Type, Size;
    MDL *MdlAddress;
    ULONG Flags;
    void *SystemBuffer;
    LIST_ENTRY ThreadListEntry;
    struct {
        NTSTATUS Status;
        ULONG Information;
    } IoStatus;
    UCHAR RequestorMode, PendingReturned, StackCount, CurrentLocation;
    BOOLEAN Cancel;
    UCHAR CancelIrql, ApcEnvironment, AllocationFlags;
    void *UserIosb, *UserEvent;
    LARGE_INTEGER Overlay;
    void (*CancelRoutine)(DEVICE_OBJECT *, IRP *);
    void *UserBuffer;
    ULONG DriverContext[4]; /* the driver's while it owns the request */
    void *Thread, *AuxiliaryBuffer;
    LIST_ENTRY ListEntry; /* likewise */
    IO_STACK_LOCATION *CurrentStackLocation;
    void *OriginalFileObject;
};
_Static_assert(sizeof(IO_STACK_LOCATION) == 0x24 && __builtin_offsetof(IRP, CurrentStackLocation) == 0x60, "IRP");
_Static_assert(__builtin_offsetof(IRP, IoStatus) == 0x18 && __builtin_offsetof(IRP, CancelRoutine) == 0x38, "IRP");
_Static_assert(sizeof(KTIMER) == 0x28 && sizeof(KDPC) == 0x20 && sizeof(KEVENT) == 0x10, "kernel objects");
_Static_assert(__builtin_offsetof(DRIVER_OBJECT, DriverUnload) == 0x34, "DRIVER_OBJECT");
_Static_assert(__builtin_offsetof(DEVICE_OBJECT, DeviceExtension) == 0x28, "DEVICE_OBJECT");

enum { NotificationEvent, SynchronizationEvent };
enum { Executive };
enum { KernelMode, UserMode };
enum { RTL_REGISTRY_ABSOLUTE, RTL_REGISTRY_SERVICES, RTL_REGISTRY_DEVICEMAP = 4 };
enum { REG_SZ = 1, REG_DWORD = 4 };
enum { FILE_DEVICE_KEYBOARD = 0x0b, FILE_DEVICE_MOUSE = 0x0f, FILE_DEVICE_SOUND = 0x1d, FILE_DEVICE_UNKNOWN = 0x22 };
enum { IRP_MJ_CREATE, IRP_MJ_CLOSE = 2, IRP_MJ_READ, IRP_MJ_WRITE, IRP_MJ_FLUSH = 9, IRP_MJ_DEVICE_CONTROL = 14, IRP_MJ_INTERNAL_DEVICE_CONTROL,
       IRP_MJ_CLEANUP = 18 };
enum { DO_BUFFERED_IO = 4, DO_DIRECT_IO = 0x10, SL_PENDING_RETURNED = 1, FILE_WRITE_DATA = 2 };
enum { MDL_MAPPED_TO_SYSTEM_VA = 1, MDL_SOURCE_IS_NONPAGED_POOL = 4 };
enum { PCIBus = 5, PCIConfiguration = 4 };
#define CTL_CODE(type, function, method, access) ((ULONG)(type) << 16 | (access) << 14 | (function) << 2 | (method))
enum { METHOD_BUFFERED, METHOD_IN_DIRECT, METHOD_OUT_DIRECT, METHOD_NEITHER };
enum { FILE_READ_ACCESS = 1, FILE_WRITE_ACCESS = 2 };

/* An imported function is called through its slot in the import table: GCC then loads and restores r2 itself. */
#define NTIMPORT(result, name, arguments) extern result(*const __imp_##name) arguments
#define KeInitializeEvent (*__imp_KeInitializeEvent)
NTIMPORT(void, KeInitializeEvent, (KEVENT *, int type, BOOLEAN state));
#define KeSetEvent (*__imp_KeSetEvent)
NTIMPORT(LONG, KeSetEvent, (KEVENT *, LONG increment, BOOLEAN wait));
#define KeInitializeTimer (*__imp_KeInitializeTimer)
NTIMPORT(void, KeInitializeTimer, (KTIMER *));
#define KeInitializeDpc (*__imp_KeInitializeDpc)
NTIMPORT(void, KeInitializeDpc, (KDPC *, KDEFERRED_ROUTINE *, void *context));
NTIMPORT(BOOLEAN, KeSetTimer, (KTIMER *, ULONG pad, ULONG due_low, LONG due_high, KDPC *));
#define KeCancelTimer (*__imp_KeCancelTimer)
NTIMPORT(BOOLEAN, KeCancelTimer, (KTIMER *));
#define KeWaitForSingleObject (*__imp_KeWaitForSingleObject)
NTIMPORT(NTSTATUS, KeWaitForSingleObject, (void *, int reason, int mode, BOOLEAN alertable, LARGE_INTEGER *timeout));
#define KeQuerySystemTime (*__imp_KeQuerySystemTime)
NTIMPORT(void, KeQuerySystemTime, (LARGE_INTEGER *));
#define KeInsertQueueDpc (*__imp_KeInsertQueueDpc)
NTIMPORT(BOOLEAN, KeInsertQueueDpc, (KDPC *, void *argument1, void *argument2));
#define KeDelayExecutionThread (*__imp_KeDelayExecutionThread)
NTIMPORT(NTSTATUS, KeDelayExecutionThread, (int mode, BOOLEAN alertable, LARGE_INTEGER *));
#define PsCreateSystemThread (*__imp_PsCreateSystemThread)
NTIMPORT(NTSTATUS, PsCreateSystemThread,
         (void **thread, ULONG access, void *attributes, void *process, void *client, void (*start)(void *), void *context));
#define ZwClose (*__imp_ZwClose)
NTIMPORT(NTSTATUS, ZwClose, (void *));
#define ExAllocatePool (*__imp_ExAllocatePool)
NTIMPORT(void *, ExAllocatePool, (int type, ULONG length)); /* 0: nonpaged */
#define ExFreePool (*__imp_ExFreePool)
NTIMPORT(void, ExFreePool, (void *));
#define HalGetInterruptVector (*__imp_HalGetInterruptVector)
NTIMPORT(ULONG, HalGetInterruptVector,
         (int interface, ULONG bus, ULONG level, ULONG vector, UCHAR *irql, ULONG *affinity));
typedef BOOLEAN KSERVICE_ROUTINE(void *interrupt, void *context);
#define IoConnectInterrupt (*__imp_IoConnectInterrupt)
NTIMPORT(NTSTATUS, IoConnectInterrupt,
         (void **interrupt, KSERVICE_ROUTINE *, void *context, ULONG *lock, ULONG vector, UCHAR irql,
          UCHAR synchronize_irql, int latched, BOOLEAN shared, ULONG affinity, BOOLEAN save_floating));
#define IoCreateDevice (*__imp_IoCreateDevice)
NTIMPORT(NTSTATUS, IoCreateDevice,
         (DRIVER_OBJECT *, ULONG extension, UNICODE_STRING *name, ULONG type, ULONG characteristics, BOOLEAN exclusive,
          DEVICE_OBJECT **));
#define IoDeleteDevice (*__imp_IoDeleteDevice)
NTIMPORT(void, IoDeleteDevice, (DEVICE_OBJECT *));
#define RtlInitUnicodeString (*__imp_RtlInitUnicodeString)
NTIMPORT(void, RtlInitUnicodeString, (UNICODE_STRING *, const WCHAR *));
#define RtlWriteRegistryValue (*__imp_RtlWriteRegistryValue)
NTIMPORT(NTSTATUS, RtlWriteRegistryValue,
         (ULONG relative_to, const WCHAR *path, const WCHAR *name, ULONG type, const void *data, ULONG length));

#define RtlMoveMemory (*__imp_RtlMoveMemory)
NTIMPORT(void, RtlMoveMemory, (void *to, const void *from, ULONG length));
#define RtlZeroMemory (*__imp_RtlZeroMemory)
NTIMPORT(void, RtlZeroMemory, (void *, ULONG length));
#define KeAcquireSpinLock (*__imp_KeAcquireSpinLock)
NTIMPORT(void, KeAcquireSpinLock, (ULONG *, UCHAR *old_irql));
#define KeReleaseSpinLock (*__imp_KeReleaseSpinLock)
NTIMPORT(void, KeReleaseSpinLock, (ULONG *, UCHAR irql));
#define KeStallExecutionProcessor (*__imp_KeStallExecutionProcessor)
NTIMPORT(void, KeStallExecutionProcessor, (ULONG microseconds));
#define HalGetBusData (*__imp_HalGetBusData)
NTIMPORT(ULONG, HalGetBusData, (int type, ULONG bus, ULONG slot, void *buffer, ULONG length));
#define HalSetBusDataByOffset (*__imp_HalSetBusDataByOffset)
NTIMPORT(ULONG, HalSetBusDataByOffset, (int type, ULONG bus, ULONG slot, void *buffer, ULONG offset, ULONG length));
NTIMPORT(BOOLEAN, HalTranslateBusAddress,
         (int interface, ULONG bus, ULONG low, LONG high, ULONG *space, LARGE_INTEGER *translated));
NTIMPORT(void *, MmMapIoSpace, (ULONG low, LONG high, ULONG length, BOOLEAN cached));
#define MmUnmapIoSpace (*__imp_MmUnmapIoSpace)
NTIMPORT(void, MmUnmapIoSpace, (void *, ULONG length));
NTIMPORT(void *, MmAllocateContiguousMemory, (ULONG length, ULONG pad, ULONG highest_low, LONG highest_high));
#define MmFreeContiguousMemory (*__imp_MmFreeContiguousMemory)
NTIMPORT(void, MmFreeContiguousMemory, (void *));
#define MmGetPhysicalAddress (*__imp_MmGetPhysicalAddress)
NTIMPORT(LARGE_INTEGER, MmGetPhysicalAddress, (void *));
#define MmMapLockedPages (*__imp_MmMapLockedPages)
NTIMPORT(void *, MmMapLockedPages, (MDL *, int mode));
#define IofCompleteRequest (*__imp_IofCompleteRequest)
NTIMPORT(void, IofCompleteRequest, (IRP *, char priority_boost));
#define IoReleaseCancelSpinLock (*__imp_IoReleaseCancelSpinLock)
NTIMPORT(void, IoReleaseCancelSpinLock, (UCHAR irql));
#define InterlockedExchange (*__imp_InterlockedExchange)
NTIMPORT(LONG, InterlockedExchange, (void *, LONG));
#define InterlockedIncrement (*__imp_InterlockedIncrement)
NTIMPORT(LONG, InterlockedIncrement, (LONG *));
#define InterlockedDecrement (*__imp_InterlockedDecrement)
NTIMPORT(LONG, InterlockedDecrement, (LONG *));
#define IoCreateSymbolicLink (*__imp_IoCreateSymbolicLink)
NTIMPORT(NTSTATUS, IoCreateSymbolicLink, (UNICODE_STRING *link, UNICODE_STRING *name));
#define IoDeleteSymbolicLink (*__imp_IoDeleteSymbolicLink)
NTIMPORT(NTSTATUS, IoDeleteSymbolicLink, (UNICODE_STRING *link));

static inline BOOLEAN KeSetTimer(KTIMER *timer, LARGE_INTEGER due, KDPC *dpc) {
    return (*__imp_KeSetTimer)(timer, 0, due.LowPart, due.HighPart, dpc);
}
static inline void InitializeListHead(LIST_ENTRY *l) {
    l->Flink = l->Blink = l;
}
static inline BOOLEAN IsListEmpty(const LIST_ENTRY *l) {
    return l->Flink == l;
}
static inline void InsertTailList(LIST_ENTRY *l, LIST_ENTRY *e) {
    e->Flink = l;
    e->Blink = l->Blink;
    l->Blink->Flink = e;
    l->Blink = e;
}
static inline void RemoveEntryList(LIST_ENTRY *e) {
    e->Blink->Flink = e->Flink;
    e->Flink->Blink = e->Blink;
}
#define CONTAINING_RECORD(p, type, member) ((type *)((char *)(p) - __builtin_offsetof(type, member)))

/* A PowerPC in little-endian mode stores a datum of 1, 2 or 4 bytes in big-endian order at its address XOR 7, 6 or 4.
 * Devices see the real bytes. So for a device's little-endian register or memory word: XOR 4 and swap. */
static inline ULONG device_read32(const void *base, ULONG offset) {
    ULONG v = *(volatile ULONG *)(((ULONG)base + offset) ^ 4);
    __asm__ volatile("eieio" ::: "memory");
    return __builtin_bswap32(v);
}
static inline void device_write32(void *base, ULONG offset, ULONG value) {
    *(volatile ULONG *)(((ULONG)base + offset) ^ 4) = __builtin_bswap32(value);
    __asm__ volatile("eieio" ::: "memory");
}

/* GCC calls these by itself, for structures; the kernel's own cannot be reached without an import slot. */
__attribute__((used)) void *memset(void *to, int value, __SIZE_TYPE__ n) {
    for (volatile UCHAR *p = to; n--;)
        *p++ = (UCHAR)value;
    return to;
}
__attribute__((used)) void *memcpy(void *to, const void *from, __SIZE_TYPE__ n) {
    volatile UCHAR *p = to;
    for (const UCHAR *q = from; n--;)
        *p++ = *q++;
    return to;
}
#endif
