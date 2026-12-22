/* The toolchain's proof: a driver that NT loads, that calls the kernel and that the kernel calls back.
 * It leaves its results in its own service key, and can be stopped (net stop hello). */
#include "ntppc.h"

typedef struct {
    KEVENT done;
    KTIMER timer;
    KDPC dpc;
    ULONG calls;
} HELLO;

static ULONG loads = 40; /* .data and its relocations: must become 41 */

static void timer_dpc(KDPC *dpc, void *context, void *argument1, void *argument2) {
    HELLO *h = context;
    if (dpc == &h->dpc)
        h->calls++;
    KeSetEvent(&h->done, 0, FALSE);
}

static void record(const WCHAR *name, ULONG value) {
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"hello", name, REG_DWORD, &value, sizeof value);
}

static void unload(DRIVER_OBJECT *driver) {
    IoDeleteDevice(driver->DeviceObject);
    record(L"Unloaded", 1);
}

NTSTATUS DriverEntry(DRIVER_OBJECT *driver, UNICODE_STRING *registry_path) {
    static const WCHAR text[] = L"Driver compilado com GCC";
    UNICODE_STRING name;
    DEVICE_OBJECT *device;
    LARGE_INTEGER due, limit, before, after;
    RtlInitUnicodeString(&name, L"\\Device\\Hello");
    NTSTATUS status = IoCreateDevice(driver, sizeof(HELLO), &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status))
        return status;
    HELLO *h = device->DeviceExtension;
    KeInitializeEvent(&h->done, NotificationEvent, FALSE);
    KeInitializeTimer(&h->timer);
    KeInitializeDpc(&h->dpc, timer_dpc, h);
    due.QuadPart = -2000000;    /* 200 ms, in units of 100 ns; negative: from now */
    limit.QuadPart = -50000000; /* 5 s */
    KeQuerySystemTime(&before);
    KeSetTimer(&h->timer, due, &h->dpc);
    status = KeWaitForSingleObject(&h->done, Executive, KernelMode, FALSE, &limit);
    KeQuerySystemTime(&after);
    KeCancelTimer(&h->timer);
    record(L"WaitStatus", status);
    record(L"TimerCalls", h->calls);
    record(L"TimerMilliseconds", (after.LowPart - before.LowPart) / 10000);
    record(L"Loads", ++loads);
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"hello", L"Message", REG_SZ, text, sizeof text);
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
