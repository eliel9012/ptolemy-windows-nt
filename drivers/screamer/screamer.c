/* Wave output for the Screamer sound chip of the Core99 Power Macs (iMac G3 slot-loading; Ptolemy), for Windows NT 4.0.
 *
 * NT's own mmdrv.dll drives it through \\.\WaveOut0. The chip always runs at 44100 Hz, 16 bits, stereo: every other
 * format, and the volume, are computed here. A ring of DMA periods plays without end while there is something to play;
 * a timer DPC refills it, so no interrupt is needed.
 *
 * Positions are source frames since the last reset, modulo 2^32. A write completes when its last frame was played. */
#include "ntppc.h"
#include "pcm.h"

enum { PERIODS = 32, FRAMES = 512, PERIOD_BYTES = FRAMES * 4, AHEAD = 16, URGENT = 3 }; /* a period: 11.6 ms */
enum { MACIO_LENGTH = 0x18000, SOUND_DMA = 0x8800, SOUND = 0x14000 };
enum { SOUND_CONTROL = 0x00, CODEC_CONTROL = 0x10, CODEC_BUSY = 1 << 24, SOUND_BYTE_SWAP = 0x40 };
enum { DMA_CONTROL = 0, DMA_STATUS = 4, DMA_COMMAND = 12, DMA_RUN = 0x8000, DMA_PAUSE = 0x4000, DMA_ACTIVE = 0x400 };
enum { OUTPUT_MORE = 0, NOP_BRANCH = 0x600c };

/* ntddwave.h, as mmdrv.dll 4.00 uses it */
#define WAVE(function, access) CTL_CODE(FILE_DEVICE_SOUND, function, METHOD_BUFFERED, access)
enum {
    WAVE_QUERY_FORMAT = WAVE(1, FILE_READ_ACCESS),
    WAVE_SET_FORMAT = WAVE(2, FILE_WRITE_ACCESS),
    WAVE_GET_CAPABILITIES = WAVE(3, FILE_READ_ACCESS),
    WAVE_SET_STATE = WAVE(4, FILE_WRITE_ACCESS),
    WAVE_GET_STATE = WAVE(5, FILE_WRITE_ACCESS),
    WAVE_GET_POSITION = WAVE(6, FILE_WRITE_ACCESS),
    WAVE_SET_VOLUME = WAVE(7, FILE_READ_ACCESS),
    WAVE_GET_VOLUME = WAVE(8, FILE_READ_ACCESS),
    WAVE_SET_LOW_PRIORITY = WAVE(16, FILE_WRITE_ACCESS),
};
enum { SET_STOP = 1, SET_PLAY, SET_RECORD, SET_RESET };
enum { STATE_IDLE = 1, STATE_STOPPED, STATE_PLAYING };
typedef struct {
    USHORT tag, channels;
    ULONG rate, bytes_per_second;
    USHORT align, bits;
} WAVE_FORMAT;
typedef struct {
    USHORT manufacturer, product;
    ULONG version;
    WCHAR name[32];
    ULONG formats;
    USHORT channels, reserved;
    ULONG support;
} WAVE_CAPS;

typedef struct {
    ULONG lock;
    KTIMER timer;
    KDPC dpc;
    BOOLEAN ticking, running, paused, unloading;
    void *owner; /* the file object that opened the device for writing */
    char *macio, *memory;
    ULONG physical;
    LIST_ENTRY queue;
    PCM pcm;
    ULONG volume[2], gain[2];
    ULONG queued, fetched, played;       /* source frames: at the end of the queue, taken by the mixer, heard */
    ULONG periods_filled, periods_played; /* since the DMA started */
    ULONG end[PERIODS];                  /* `fetched` when each period was full */
} SOUND_DEVICE;

/* What a queued write needs, in its DriverContext */
enum { WRITE_END, WRITE_TAKEN, WRITE_BYTES, WRITE_DATA };

static SOUND_DEVICE *sound_of(DEVICE_OBJECT *device) {
    return device->DeviceExtension;
}
static void complete(IRP *irp, NTSTATUS status, ULONG information) {
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    IofCompleteRequest(irp, NT_SUCCESS(status) ? 8 : 0);
}
/* With the lock: takes a write off the queue. FALSE when it is being cancelled: write_cancel() then completes it. */
static BOOLEAN take(IRP *irp, LIST_ENTRY *done, NTSTATUS status) {
    RemoveEntryList(&irp->ListEntry);
    if (!InterlockedExchange(&irp->CancelRoutine, 0)) {
        InitializeListHead(&irp->ListEntry);
        return FALSE;
    }
    irp->IoStatus.Status = status;
    InsertTailList(done, &irp->ListEntry);
    return TRUE;
}
/* Without the lock. */
static void complete_all(LIST_ENTRY *done) {
    while (!IsListEmpty(done)) {
        IRP *irp = CONTAINING_RECORD(done->Flink, IRP, ListEntry);
        RemoveEntryList(&irp->ListEntry);
        complete(irp, irp->IoStatus.Status, NT_SUCCESS(irp->IoStatus.Status) ? irp->DriverContext[WRITE_BYTES] : 0);
    }
}

static void codec_write(SOUND_DEVICE *s, ULONG reg, ULONG value) {
    for (int i = 0; i < 100 && device_read32(s->macio, SOUND + CODEC_CONTROL) & CODEC_BUSY; i++)
        KeStallExecutionProcessor(10);
    device_write32(s->macio, SOUND + CODEC_CONTROL, reg << 12 | value);
}
static void dma_stop(SOUND_DEVICE *s) {
    device_write32(s->macio, SOUND_DMA + DMA_CONTROL, (DMA_RUN | DMA_PAUSE) << 16);
    for (int i = 0; i < 100 && device_read32(s->macio, SOUND_DMA + DMA_STATUS) & DMA_ACTIVE; i++)
        KeStallExecutionProcessor(10);
    s->running = FALSE;
}
static void dma_start(SOUND_DEVICE *s) {
    device_write32(s->macio, SOUND_DMA + DMA_COMMAND, s->physical);
    __asm__ volatile("sync" ::: "memory");
    device_write32(s->macio, SOUND_DMA + DMA_CONTROL, (DMA_RUN | DMA_PAUSE) << 16 | DMA_RUN);
    s->running = TRUE;
}
static ULONG *period(SOUND_DEVICE *s, ULONG n) {
    return (ULONG *)(s->memory + 0x1000 + n % PERIODS * PERIOD_BYTES);
}

/* The next queued source frame, NULL when there is none. */
static const UCHAR *next_frame(SOUND_DEVICE *s) {
    ULONG bytes = pcm_frame_bytes(&s->pcm);
    for (LIST_ENTRY *e = s->queue.Flink; e != &s->queue; e = e->Flink) {
        ULONG *w = CONTAINING_RECORD(e, IRP, ListEntry)->DriverContext;
        if (w[WRITE_TAKEN] + bytes <= w[WRITE_BYTES]) {
            const UCHAR *p = (const UCHAR *)w[WRITE_DATA] + w[WRITE_TAKEN];
            w[WRITE_TAKEN] += bytes;
            s->fetched++;
            return p;
        }
    }
    return NULL;
}
static void fill_period(SOUND_DEVICE *s) {
    ULONG *out = period(s, s->periods_filled);
    for (ULONG i = 0; i < FRAMES; i++) {
        s->pcm.phase += s->pcm.step;
        for (; s->pcm.phase >> 16; s->pcm.phase -= 65536)
            pcm_feed(&s->pcm, next_frame(s));
        *(ULONG *)((ULONG)(out + i) ^ 4) = pcm_output(&s->pcm, s->gain);
    }
    s->end[s->periods_filled++ % PERIODS] = s->fetched;
}
/* With the lock: brings the play position up to the DMA's, completes what was heard and refills the ring. */
static void service(SOUND_DEVICE *s, LIST_ENTRY *done) {
    if (s->running) {
        ULONG now = (device_read32(s->macio, SOUND_DMA + DMA_COMMAND) - s->physical) / 16;
        while (s->periods_played % PERIODS != now % PERIODS) {
            /* What was not filled in time is silence, not an old period. */
            ULONG *p = period(s, s->periods_played);
            for (int i = 0; i < FRAMES; i++)
                p[i] = 0;
            if (s->periods_played < s->periods_filled)
                s->played = s->end[s->periods_played % PERIODS];
            s->periods_played++;
        }
    }
    while (!IsListEmpty(&s->queue)) {
        IRP *irp = CONTAINING_RECORD(s->queue.Flink, IRP, ListEntry);
        if ((LONG)(s->played - irp->DriverContext[WRITE_END]) < 0)
            break;
        take(irp, done, STATUS_SUCCESS);
    }
    if (s->paused)
        return;
    if (!s->running) {
        if (s->fetched == s->queued)
            return;
        s->periods_filled = s->periods_played = 0;
    } else if ((LONG)(s->periods_filled - s->periods_played) < 1)
        s->periods_filled = s->periods_played + 1; /* late: the current period is lost */
    /* A period that the queue cannot fill yet waits for more data until it is urgent. */
    while (s->periods_filled - s->periods_played < AHEAD && s->fetched != s->queued) {
        ULONG ahead = s->periods_filled - s->periods_played;
        if (pcm_needs(&s->pcm, FRAMES) > s->queued - s->fetched && ahead >= URGENT)
            break;
        fill_period(s);
    }
    /* The mixer holds the last frame back, so the DMA stops only one period of silence after the end. */
    while (s->fetched == s->queued && s->periods_filled - s->periods_played < URGENT)
        fill_period(s);
    if (!s->running)
        dma_start(s);
    else if (s->fetched == s->queued && s->played == s->queued && IsListEmpty(&s->queue) && s->periods_played >= 2 &&
             s->end[(s->periods_played - 2) % PERIODS] == s->queued)
        dma_stop(s);
}
static void tick_later(SOUND_DEVICE *s) {
    LARGE_INTEGER due;
    due.QuadPart = -100000; /* 10 ms */
    s->ticking = TRUE;
    KeSetTimer(&s->timer, due, &s->dpc);
}
static void sound_dpc(KDPC *dpc, void *context, void *argument1, void *argument2) {
    SOUND_DEVICE *s = context;
    LIST_ENTRY done;
    UCHAR irql;
    InitializeListHead(&done);
    KeAcquireSpinLock(&s->lock, &irql);
    service(s, &done);
    s->ticking = FALSE;
    if (!s->unloading && !s->paused && (s->running || !IsListEmpty(&s->queue)))
        tick_later(s);
    KeReleaseSpinLock(&s->lock, irql);
    complete_all(&done);
}
/* With the lock: silence, an empty queue and position zero. */
static void reset(SOUND_DEVICE *s, LIST_ENTRY *done, NTSTATUS status) {
    dma_stop(s);
    while (!IsListEmpty(&s->queue))
        take(CONTAINING_RECORD(s->queue.Flink, IRP, ListEntry), done, status);
    s->queued = s->fetched = s->played = 0;
    s->paused = FALSE;
    pcm_format(&s->pcm, s->pcm.rate, s->pcm.channels, s->pcm.bits);
}

static void write_cancel(DEVICE_OBJECT *device, IRP *irp) {
    SOUND_DEVICE *s = sound_of(device);
    UCHAR irql;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    KeAcquireSpinLock(&s->lock, &irql);
    if (!IsListEmpty(&irp->ListEntry)) { /* else take() already removed it */
        ULONG *w = irp->DriverContext, frame = pcm_frame_bytes(&s->pcm);
        ULONG left = w[WRITE_BYTES] / frame - w[WRITE_TAKEN] / frame;
        for (LIST_ENTRY *e = irp->ListEntry.Flink; e != &s->queue; e = e->Flink)
            CONTAINING_RECORD(e, IRP, ListEntry)->DriverContext[WRITE_END] -= left;
        s->queued -= left;
        RemoveEntryList(&irp->ListEntry);
    }
    KeReleaseSpinLock(&s->lock, irql);
    complete(irp, STATUS_CANCELLED, 0);
}
static NTSTATUS sound_write(DEVICE_OBJECT *device, IRP *irp) {
    SOUND_DEVICE *s = sound_of(device);
    IO_STACK_LOCATION *stack = irp->CurrentStackLocation;
    ULONG bytes = stack->Parameters.Write.Length, frames;
    MDL *mdl = irp->MdlAddress;
    UCHAR irql;
    NTSTATUS status = STATUS_SUCCESS;
    char *data = NULL;
    if (stack->FileObject != s->owner)
        status = STATUS_INVALID_DEVICE_REQUEST;
    else if (bytes) {
        data = mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)
                       ? mdl->MappedSystemVa
                       : MmMapLockedPages(mdl, KernelMode);
        if (!data)
            status = STATUS_INSUFFICIENT_RESOURCES;
    }
    if (!NT_SUCCESS(status) || !bytes) {
        complete(irp, status, 0);
        return status;
    }
    KeAcquireSpinLock(&s->lock, &irql);
    frames = bytes / pcm_frame_bytes(&s->pcm);
    irp->DriverContext[WRITE_TAKEN] = 0;
    irp->DriverContext[WRITE_BYTES] = bytes;
    irp->DriverContext[WRITE_DATA] = (ULONG)data;
    irp->DriverContext[WRITE_END] = s->queued + frames;
    stack->Control |= SL_PENDING_RETURNED;
    InterlockedExchange(&irp->CancelRoutine, (LONG)write_cancel);
    if (irp->Cancel && InterlockedExchange(&irp->CancelRoutine, 0)) {
        KeReleaseSpinLock(&s->lock, irql);
        complete(irp, STATUS_CANCELLED, 0);
        return STATUS_PENDING;
    }
    s->queued += frames;
    InsertTailList(&s->queue, &irp->ListEntry);
    /* The timer starts the DMA, so that the writes that follow at once are in the first periods too. */
    if (!s->ticking && !s->paused)
        tick_later(s);
    KeReleaseSpinLock(&s->lock, irql);
    return STATUS_PENDING;
}

static NTSTATUS set_state(SOUND_DEVICE *s, ULONG state) {
    LIST_ENTRY done;
    UCHAR irql;
    NTSTATUS status = STATUS_SUCCESS;
    InitializeListHead(&done);
    KeAcquireSpinLock(&s->lock, &irql);
    if (state == SET_RESET)
        reset(s, &done, STATUS_SUCCESS);
    else if (state == SET_STOP) {
        service(s, &done);
        s->paused = TRUE;
        if (s->running)
            device_write32(s->macio, SOUND_DMA + DMA_CONTROL, DMA_PAUSE << 16 | DMA_PAUSE);
    } else if (state == SET_PLAY) {
        s->paused = FALSE;
        if (s->running)
            device_write32(s->macio, SOUND_DMA + DMA_CONTROL, DMA_PAUSE << 16);
        if (!s->ticking && (s->running || !IsListEmpty(&s->queue)))
            tick_later(s);
    } else
        status = STATUS_INVALID_PARAMETER;
    KeReleaseSpinLock(&s->lock, irql);
    complete_all(&done);
    return status;
}
static NTSTATUS sound_control(DEVICE_OBJECT *device, IRP *irp) {
    static const WCHAR name[] = L"Som do Power Mac (Screamer)";
    SOUND_DEVICE *s = sound_of(device);
    IO_STACK_LOCATION *stack = irp->CurrentStackLocation;
    ULONG in = stack->Parameters.DeviceIoControl.InputBufferLength, *buffer = irp->SystemBuffer;
    ULONG out = stack->Parameters.DeviceIoControl.OutputBufferLength, size = 0;
    NTSTATUS status = STATUS_SUCCESS;
    UCHAR irql;
    PCM pcm;
    switch (stack->Parameters.DeviceIoControl.IoControlCode) {
    case WAVE_QUERY_FORMAT:
    case WAVE_SET_FORMAT: {
        const WAVE_FORMAT *f = irp->SystemBuffer;
        if (in < sizeof *f)
            status = STATUS_BUFFER_TOO_SMALL;
        else if (f->tag != 1 || !pcm_format(&pcm, f->rate, f->channels, f->bits))
            status = STATUS_NOT_SUPPORTED; /* mmdrv.dll makes it "format not supported" */
        else if (stack->Parameters.DeviceIoControl.IoControlCode == WAVE_SET_FORMAT) {
            KeAcquireSpinLock(&s->lock, &irql);
            if (IsListEmpty(&s->queue)) {
                LIST_ENTRY none;
                InitializeListHead(&none);
                reset(s, &none, STATUS_SUCCESS);
                s->pcm = pcm;
            } else
                status = STATUS_DEVICE_BUSY;
            KeReleaseSpinLock(&s->lock, irql);
        }
        break;
    }
    case WAVE_GET_CAPABILITIES: {
        WAVE_CAPS caps = {.manufacturer = 0xffff, .version = 0x100, .formats = 0xfff, .channels = 2, .support = 4 | 8};
        for (ULONG i = 0; i < sizeof name / 2; i++)
            caps.name[i] = name[i];
        size = out < sizeof caps ? out : sizeof caps;
        for (ULONG i = 0; i < size; i++)
            ((UCHAR *)buffer)[i] = ((UCHAR *)&caps)[i];
        break;
    }
    case WAVE_SET_STATE:
        status = in < 4 ? STATUS_BUFFER_TOO_SMALL : set_state(s, *buffer);
        break;
    case WAVE_GET_STATE:
        size = 4;
        if (out >= size)
            *buffer = s->paused ? STATE_STOPPED : IsListEmpty(&s->queue) ? STATE_IDLE : STATE_PLAYING;
        break;
    case WAVE_GET_POSITION:
        size = 8;
        if (out >= size) {
            LIST_ENTRY done;
            InitializeListHead(&done);
            KeAcquireSpinLock(&s->lock, &irql);
            service(s, &done);
            buffer[0] = s->played;
            buffer[1] = s->played * pcm_frame_bytes(&s->pcm);
            KeReleaseSpinLock(&s->lock, irql);
            complete_all(&done);
        }
        break;
    case WAVE_SET_VOLUME:
        if (in < 8)
            status = STATUS_BUFFER_TOO_SMALL;
        else
            for (int i = 0; i < 2; i++) {
                s->volume[i] = buffer[i];
                s->gain[i] = (buffer[i] >> 16) + (buffer[i] >> 31); /* full volume is exactly 65536 */
            }
        break;
    case WAVE_GET_VOLUME:
        size = 8;
        if (out >= size) {
            buffer[0] = s->volume[0];
            buffer[1] = s->volume[1];
        }
        break;
    case WAVE_SET_LOW_PRIORITY:
        break;
    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
    }
    if (size > out) {
        status = STATUS_BUFFER_TOO_SMALL;
        size = 0;
    }
    complete(irp, status, size);
    return status;
}
/* Anyone may open the device to ask about it; one file object at a time may play. */
static NTSTATUS sound_create(DEVICE_OBJECT *device, IRP *irp) {
    SOUND_DEVICE *s = sound_of(device);
    IO_STACK_LOCATION *stack = irp->CurrentStackLocation;
    NTSTATUS status = STATUS_SUCCESS;
    UCHAR irql;
    if (stack->Parameters.Create.SecurityContext->DesiredAccess & FILE_WRITE_DATA) {
        KeAcquireSpinLock(&s->lock, &irql);
        if (s->owner)
            status = STATUS_DEVICE_BUSY;
        else
            s->owner = stack->FileObject;
        KeReleaseSpinLock(&s->lock, irql);
    }
    complete(irp, status, 0);
    return status;
}
static NTSTATUS sound_cleanup(DEVICE_OBJECT *device, IRP *irp) {
    SOUND_DEVICE *s = sound_of(device);
    LIST_ENTRY done;
    UCHAR irql;
    InitializeListHead(&done);
    KeAcquireSpinLock(&s->lock, &irql);
    if (irp->CurrentStackLocation->FileObject == s->owner) {
        reset(s, &done, STATUS_CANCELLED);
        s->owner = NULL;
    }
    KeReleaseSpinLock(&s->lock, irql);
    complete_all(&done);
    complete(irp, STATUS_SUCCESS, 0);
    return STATUS_SUCCESS;
}
static NTSTATUS sound_close(DEVICE_OBJECT *device, IRP *irp) {
    complete(irp, STATUS_SUCCESS, 0);
    return STATUS_SUCCESS;
}

/* KeyLargo, the I/O chip that holds the sound registers: its first PCI base address, mapped. It is on PCI bus 1, whose
 * addresses maciNTosh's HAL refuses to translate; UniNorth's PCI memory addresses are the processor's own. */
static char *map_macio(void) {
    ULONG config[16];
    for (ULONG bus = 0; bus < 8; bus++)
        for (ULONG slot = 0; slot < 32; slot++)
            if (HalGetBusData(PCIConfiguration, bus, slot, config, sizeof config) == sizeof config &&
                (config[0] == 0x0022106b || config[0] == 0x0025106b)) /* KeyLargo, Pangea */
                return (*__imp_MmMapIoSpace)(config[4] & ~15u, 0, MACIO_LENGTH, FALSE);
    return NULL;
}
static void sound_unload(DRIVER_OBJECT *driver) {
    SOUND_DEVICE *s = sound_of(driver->DeviceObject);
    UNICODE_STRING link;
    UCHAR irql;
    KeAcquireSpinLock(&s->lock, &irql);
    s->unloading = TRUE;
    dma_stop(s);
    KeReleaseSpinLock(&s->lock, irql);
    KeCancelTimer(&s->timer);
    RtlInitUnicodeString(&link, L"\\DosDevices\\WaveOut0");
    IoDeleteSymbolicLink(&link);
    MmFreeContiguousMemory(s->memory);
    MmUnmapIoSpace(s->macio, MACIO_LENGTH);
    IoDeleteDevice(driver->DeviceObject);
}
NTSTATUS DriverEntry(DRIVER_OBJECT *driver, UNICODE_STRING *registry_path) {
    UNICODE_STRING name, link;
    DEVICE_OBJECT *device;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WaveOut0");
    RtlInitUnicodeString(&link, L"\\DosDevices\\WaveOut0");
    status = IoCreateDevice(driver, sizeof(SOUND_DEVICE), &name, FILE_DEVICE_SOUND, 0, FALSE, &device);
    if (!NT_SUCCESS(status))
        return status;
    SOUND_DEVICE *s = sound_of(device); /* the I/O manager cleared it */
    status = STATUS_NO_SUCH_DEVICE;
    s->macio = map_macio();
    if (!s->macio)
        goto no_macio;
    status = STATUS_INSUFFICIENT_RESOURCES;
    s->memory = (*__imp_MmAllocateContiguousMemory)(0x1000 + PERIODS * PERIOD_BYTES, 0, 0x7fffffff, 0);
    if (!s->memory)
        goto no_memory;
    s->physical = MmGetPhysicalAddress(s->memory).LowPart;
    for (ULONG i = 0; i < (0x1000 + PERIODS * PERIOD_BYTES) / 4; i++)
        ((ULONG *)s->memory)[i] = 0;
    for (ULONG i = 0; i < PERIODS; i++) {
        device_write32(s->memory, 16 * i, OUTPUT_MORE << 16 | PERIOD_BYTES);
        device_write32(s->memory, 16 * i + 4, s->physical + 0x1000 + i * PERIOD_BYTES);
    }
    device_write32(s->memory, 16 * PERIODS, (ULONG)NOP_BRANCH << 16);
    device_write32(s->memory, 16 * PERIODS + 8, s->physical);

    KeInitializeTimer(&s->timer);
    KeInitializeDpc(&s->dpc, sound_dpc, s);
    InitializeListHead(&s->queue);
    pcm_format(&s->pcm, 44100, 2, 16);
    s->volume[0] = s->volume[1] = 0xffffffff;
    s->gain[0] = s->gain[1] = 65536;
    dma_stop(s);
    device_write32(s->macio, SOUND + SOUND_CONTROL, 0x11); /* subframe 0 in and out, 44100 Hz */
    device_write32(s->macio, SOUND + SOUND_BYTE_SWAP, 0);
    codec_write(s, 0, 0);
    codec_write(s, 1, 0); /* nothing muted */
    codec_write(s, 2, 0); /* headphones and */
    codec_write(s, 4, 0); /* speaker: no attenuation */
    codec_write(s, 5, 0);
    codec_write(s, 6, 0); /* powered */

    status = IoCreateSymbolicLink(&link, &name);
    if (!NT_SUCCESS(status))
        goto no_link;
    device->Flags |= DO_DIRECT_IO;
    driver->MajorFunction[IRP_MJ_CREATE] = sound_create;
    driver->MajorFunction[IRP_MJ_CLOSE] = sound_close;
    driver->MajorFunction[IRP_MJ_CLEANUP] = sound_cleanup;
    driver->MajorFunction[IRP_MJ_WRITE] = sound_write;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = sound_control;
    driver->DriverUnload = sound_unload;
    return STATUS_SUCCESS;
no_link:
    MmFreeContiguousMemory(s->memory);
no_memory:
    MmUnmapIoSpace(s->macio, MACIO_LENGTH);
no_macio:
    IoDeleteDevice(device);
    return status;
}
