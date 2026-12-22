/* USB keyboards and mice for Windows NT 4.0 on the Power Macs whose only inputs are USB (iMac G3 and later): the OHCI host
 * controllers, hubs, boot keyboards, and the mice and absolute pointers that hid.h understands.
 *
 * It is a port driver, as NT's i8042prt: kbdclass and mouclass connect to \Device\KeyboardPortN and \Device\PointerPortN,
 * which exist from the start, and all keyboards and mice feed them, whenever they are plugged in.
 *
 * Each controller has a thread, which owns the devices (it resets ports, reads descriptors, recovers from errors), and a DPC,
 * which takes the finished transfers. The DPC runs on the controller's interrupt, and on a timer that also repeats held keys,
 * so that a machine without the interrupt still has a keyboard. What both use is behind `lock`. */
#include "ntppc.h"
#include "hid.h"

enum { /* OHCI 1.0a registers */
    CONTROL = 0x04, COMMAND = 0x08, INT_STATUS = 0x0c, INT_ENABLE = 0x10, INT_DISABLE = 0x14, HCCA = 0x18, CONTROL_HEAD = 0x20,
    CONTROL_CURRENT = 0x24, BULK_HEAD = 0x28, BULK_CURRENT = 0x2c, FM_INTERVAL = 0x34, PERIODIC_START = 0x40, LS_THRESHOLD = 0x44,
    RH_DESCRIPTOR = 0x48, RH_STATUS = 0x50, RH_PORT = 0x54,
};
enum { CONTROL_RUN = 0x97, /* operational, periodic and control lists, 4:1 */ COMMAND_RESET = 1, COMMAND_CONTROL_FILLED = 2 };
enum { INT_DONE = 2, INT_FATAL = 0x10, INT_ROOT = 0x40, INT_USED = INT_DONE | INT_FATAL | INT_ROOT };
#define INT_MASTER 0x80000000u
/* A port's status, the same in a root hub register and a hub's answer; the changes are 16 bits higher. */
enum { PORT_CONNECTED = 1, PORT_ENABLED = 2, PORT_RESET = 0x10, PORT_POWER = 0x100, PORT_LOW_SPEED = 0x200, PORT_CHANGES = 0x1f0000 };
enum { ED_SKIP = 0x4000, ED_LOW_SPEED = 0x2000, ED_IN = 0x1000 };
enum { TD_ROUND = 1 << 18, TD_SETUP = 0, TD_OUT = 1 << 19, TD_IN = 2 << 19, TD_DATA0 = 2 << 24, TD_DATA1 = 3 << 24 };
#define TD_NOT_DONE 0xf0000000u
enum { DEVICES = 32, PIPES = 16, REPORT = 64, TRANSFER = 1024, TICK_MS = 10 };
/* The memory shared with the controller */
enum {
    AT_HCCA = 0, AT_DONE_HEAD = 0x84, AT_CONTROL_ED = 0x100, AT_CONTROL_TD = 0x110, AT_PIPE_ED = 0x200, AT_PIPE_TD = 0x300,
    AT_SETUP = 0x500, AT_REPORT = 0x800, AT_DATA = 0x1000, DMA_BYTES = 0x2000,
};
_Static_assert(AT_PIPE_TD + PIPES * 32 <= AT_SETUP && AT_REPORT + PIPES * REPORT <= AT_DATA, "DMA layout");

typedef struct {
    BOOLEAN used, low_speed;
    UCHAR packet, parent, port, ports; /* of endpoint 0; where it is plugged in; how many it has, if it is a hub */
    ULONG bad;                         /* a hub's ports whose device did not answer: left alone until replugged */
} DEVICE; /* device 0 is the root hub; the others answer at their number */
typedef struct {
    BOOLEAN used, changed;
    UCHAR kind, device, interface, endpoint, size, next, error, errors;
    HID_KEYS keys;
    HID_POINTER pointer;
    ULONG buttons;
    int repeat_in; /* ms */
} PIPE;
enum { HUB, KEYBOARD, POINTER };

typedef struct {
    USHORT unit, make, flags, reserved;
    ULONG extra;
} KEYBOARD_INPUT;
typedef struct {
    USHORT unit, flags, button_flags, button_data;
    ULONG raw_buttons;
    LONG x, y;
    ULONG extra;
} MOUSE_INPUT;
_Static_assert(sizeof(KEYBOARD_INPUT) == 12 && sizeof(MOUSE_INPUT) == 24, "input packets");
typedef void CLASS_SERVICE(DEVICE_OBJECT *, void *start, void *end, ULONG *consumed);
typedef struct {
    DEVICE_OBJECT *device;
    CLASS_SERVICE *service;
} CONNECTION;
typedef struct {
    BOOLEAN keyboard;
    LONG enabled; /* how many times: whoever opens and closes the class device (NTVDM does) enables and disables it once more */
    CONNECTION to;
} PORT;

typedef struct _HOST {
    struct _HOST *other;
    char *regs, *dma;
    ULONG physical, lock;
    void *interrupt;
    KDPC dpc, tick_dpc;
    KTIMER tick;
    KEVENT wake, transferred;
    LARGE_INTEGER then;
    BOOLEAN fatal;
    ULONG transfer_error, leds;
    DEVICE device[DEVICES];
    PIPE pipe[PIPES];
    UCHAR config[TRANSFER], data[TRANSFER];
} HOST;

static HOST *hosts;
static PORT *keyboard_port, *pointer_port;
static ULONG leds, repeat_delay = 250, repeat_ms = 33;

static ULONG reg(HOST *h, ULONG at) {
    return device_read32(h->regs, at);
}
static void set(HOST *h, ULONG at, ULONG value) {
    device_write32(h->regs, at, value);
}
static ULONG get32(HOST *h, ULONG at) {
    return device_read32(h->dma, at);
}
static void put32(HOST *h, ULONG at, ULONG value) {
    device_write32(h->dma, at, value);
}
static void get_bytes(HOST *h, UCHAR *to, ULONG at, ULONG n) { /* see device_read32 */
    for (ULONG i = 0; i < n; i++)
        to[i] = *(volatile UCHAR *)((ULONG)(h->dma + at + i) ^ 7);
}
static void put_bytes(HOST *h, ULONG at, const UCHAR *from, ULONG n) {
    for (ULONG i = 0; i < n; i++)
        *(volatile UCHAR *)((ULONG)(h->dma + at + i) ^ 7) = from[i];
}
static void put_td(HOST *h, ULONG at, ULONG flags, ULONG buffer, ULONG length, ULONG next) {
    put32(h, at, TD_NOT_DONE | flags);
    put32(h, at + 4, length ? h->physical + buffer : 0);
    put32(h, at + 8, h->physical + next);
    put32(h, at + 12, length ? h->physical + buffer + length - 1 : 0);
}
static void pause(int ms) {
    LARGE_INTEGER t;
    t.QuadPart = ms * -10000ll;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}

/* ---- To the class drivers. At DISPATCH_LEVEL. ---- */
static void deliver(PORT *port, void *start, void *end) {
    ULONG consumed = 0;
    if (start != end && port->enabled > 0 && port->to.service)
        port->to.service(port->to.device, start, end, &consumed);
}
typedef struct {
    ULONG count;
    KEYBOARD_INPUT key[40]; /* the most one report can change: 6 keys up, 6 down, two codes each, 8 modifiers */
} KEYS;
static void add_key(void *to, unsigned scan, unsigned flags) {
    KEYS *k = to;
    if (k->count < 40) {
        KEYBOARD_INPUT *i = &k->key[k->count++];
        i->unit = i->reserved = 0;
        i->make = (USHORT)scan;
        i->flags = (USHORT)flags;
        i->extra = 0;
    }
}
static void keyboard_report(PIPE *p, const UCHAR report[8]) {
    KEYS k;
    k.count = 0;
    if (hid_keyboard(&p->keys, report, add_key, &k))
        p->repeat_in = (int)repeat_delay;
    deliver(keyboard_port, k.key, k.key + k.count);
}
static void repeat_key(PIPE *p, int elapsed) {
    KEYS k;
    if (!p->keys.repeat || (p->repeat_in -= elapsed) > 0)
        return;
    p->repeat_in += (int)repeat_ms;
    if (p->repeat_in < 0)
        p->repeat_in = 0;
    k.count = 0;
    hid_key(&p->keys, p->keys.repeat, 1, add_key, &k);
    deliver(keyboard_port, k.key, k.key + k.count);
}
static void pointer_report(PIPE *p, const HID_MOTION *m) {
    static const USHORT down[3] = {1, 4, 0x10};
    ULONG changed = p->buttons ^ m->buttons;
    MOUSE_INPUT i;
    memset(&i, 0, sizeof i);
    for (int b = 0; b < 3; b++)
        if (changed >> b & 1)
            i.button_flags |= m->buttons >> b & 1 ? down[b] : down[b] << 1;
    if (m->wheel) {
        i.button_flags |= 0x400;
        i.button_data = (USHORT)(m->wheel * 120);
    }
    i.flags = (USHORT)m->absolute;
    i.raw_buttons = p->buttons = m->buttons;
    i.x = m->x;
    i.y = m->y;
    if (i.button_flags || m->absolute || m->x || m->y)
        deliver(pointer_port, &i, &i + 1);
}
/* The device went away with keys or buttons down. */
static void let_go(PIPE *p) {
    static const UCHAR nothing[8];
    HID_MOTION m;
    if (p->kind == KEYBOARD)
        keyboard_report(p, nothing);
    else if (p->kind == POINTER && p->buttons) {
        memset(&m, 0, sizeof m);
        pointer_report(p, &m);
    }
}

/* ---- Interrupt pipes: one transfer at a time, in two descriptors that take turns ---- */
static ULONG pipe_ed(ULONG n) {
    return AT_PIPE_ED + n * 16;
}
static ULONG pipe_td(ULONG n, ULONG k) {
    return AT_PIPE_TD + n * 32 + (k & 1) * 16;
}
static void arm(HOST *h, ULONG n) {
    PIPE *p = &h->pipe[n];
    put_td(h, pipe_td(n, p->next), TD_IN | TD_ROUND, AT_REPORT + n * REPORT, p->size, pipe_td(n, p->next + 1u));
    p->next ^= 1;
    put32(h, pipe_ed(n) + 4, h->physical + pipe_td(n, p->next));
}
/* Endpoint n is polled every 8 ms, in the frames with n modulo 8. */
static void link_pipes(HOST *h) {
    for (ULONG c = 0; c < 8; c++) {
        ULONG head = 0;
        for (ULONG n = c; n < PIPES; n += 8)
            if (h->pipe[n].used) {
                put32(h, pipe_ed(n) + 12, head);
                head = h->physical + pipe_ed(n);
            }
        for (ULONG i = c; i < 32; i += 8)
            put32(h, AT_HCCA + i * 4, head);
    }
}
static void received(HOST *h, ULONG n, ULONG td) {
    PIPE *p = &h->pipe[n];
    ULONG code = get32(h, td) >> 28, left = get32(h, td + 4), length = p->size;
    UCHAR report[REPORT];
    HID_MOTION m;
    if (!p->used)
        return;
    if (code) {
        p->error = (UCHAR)code;
        KeSetEvent(&h->wake, 0, FALSE);
        return;
    }
    if (left)
        length = left - (h->physical + AT_REPORT + n * REPORT);
    if (length > p->size)
        length = 0;
    get_bytes(h, report, AT_REPORT + n * REPORT, length);
    p->errors = 0;
    if (p->kind == KEYBOARD && length == 8)
        keyboard_report(p, report);
    else if (p->kind == POINTER && hid_pointer(&p->pointer, report, (int)length, &m))
        pointer_report(p, &m);
    else if (p->kind == HUB) {
        p->changed = TRUE;
        KeSetEvent(&h->wake, 0, FALSE);
    }
    arm(h, n);
}
/* What the controller has finished. With the lock. */
static void service(HOST *h) {
    ULONG status = reg(h, INT_STATUS);
    if (status == ~0u)
        return;
    if (status & INT_DONE) {
        ULONG td = get32(h, AT_DONE_HEAD) & ~15u;
        set(h, INT_STATUS, INT_DONE);
        for (int limit = 0; td && limit < 64; limit++) {
            ULONG at = td - h->physical;
            if (at >= AT_SETUP)
                break;
            td = get32(h, at + 8) & ~15u;
            if (at >= AT_PIPE_TD)
                received(h, (at - AT_PIPE_TD) / 32, at);
            else if (at >= AT_CONTROL_TD) {
                ULONG code = get32(h, at) >> 28;
                if (code)
                    h->transfer_error = code;
                if (code || at == AT_CONTROL_TD + 32)
                    KeSetEvent(&h->transferred, 0, FALSE);
            }
        }
    }
    if (status & INT_ROOT) {
        set(h, INT_STATUS, INT_ROOT);
        KeSetEvent(&h->wake, 0, FALSE);
    }
    if (status & INT_FATAL) {
        set(h, INT_STATUS, INT_FATAL);
        h->fatal = TRUE;
        KeSetEvent(&h->wake, 0, FALSE);
    }
}
static BOOLEAN interrupt(void *object, void *context) {
    HOST *h = context;
    ULONG enabled = reg(h, INT_ENABLE);
    if (!(enabled & INT_MASTER) || !(reg(h, INT_STATUS) & enabled & INT_USED))
        return FALSE;
    set(h, INT_DISABLE, INT_MASTER);
    reg(h, INT_ENABLE); /* the write has arrived */
    KeInsertQueueDpc(&h->dpc, NULL, NULL);
    return TRUE;
}
static void finished(KDPC *dpc, void *context, void *argument1, void *argument2) {
    HOST *h = context;
    UCHAR irql;
    KeAcquireSpinLock(&h->lock, &irql);
    service(h);
    KeReleaseSpinLock(&h->lock, irql);
    if (h->interrupt)
        set(h, INT_ENABLE, INT_MASTER);
}
static void again(HOST *h) {
    LARGE_INTEGER due;
    due.QuadPart = TICK_MS * -10000ll;
    KeSetTimer(&h->tick, due, &h->tick_dpc);
}
static void tick(KDPC *dpc, void *context, void *argument1, void *argument2) {
    HOST *h = context;
    LARGE_INTEGER now;
    LONG elapsed;
    UCHAR irql;
    KeQuerySystemTime(&now);
    elapsed = now.QuadPart - h->then.QuadPart > 1000000 || now.QuadPart < h->then.QuadPart
                      ? TICK_MS /* the clock was set */
                      : (LONG)(now.LowPart - h->then.LowPart) / 10000;
    h->then = now;
    KeAcquireSpinLock(&h->lock, &irql);
    service(h);
    for (ULONG n = 0; n < PIPES; n++)
        if (h->pipe[n].used && h->pipe[n].kind == KEYBOARD)
            repeat_key(&h->pipe[n], elapsed);
    KeReleaseSpinLock(&h->lock, irql);
    again(h);
}

/* ---- The thread: control transfers ---- */
/* The number of bytes moved, or -1. The control endpoint's list is always there and empty (head = tail) between two. */
static int control(HOST *h, ULONG number, ULONG type, ULONG request, ULONG value, ULONG index, void *data, ULONG length) {
    enum { SETUP = AT_CONTROL_TD, DATA = SETUP + 16, STATUS = SETUP + 32, END = SETUP + 48 };
    const DEVICE *d = &h->device[number & 127];
    UCHAR s[8] = {(UCHAR)type, (UCHAR)request, (UCHAR)value, (UCHAR)(value >> 8), (UCHAR)index, (UCHAR)(index >> 8), (UCHAR)length,
                  (UCHAR)(length >> 8)};
    BOOLEAN in = type >> 7;
    ULONG left;
    LARGE_INTEGER limit;
    put_bytes(h, AT_SETUP, s, 8);
    if (!in)
        put_bytes(h, AT_DATA, data, length);
    put_td(h, SETUP, TD_SETUP | TD_DATA0, AT_SETUP, 8, length ? DATA : STATUS);
    put_td(h, DATA, (in ? TD_IN : TD_OUT) | TD_DATA1 | TD_ROUND, AT_DATA, length, STATUS);
    put_td(h, STATUS, (in ? TD_OUT : TD_IN) | TD_DATA1, 0, 0, END);
    put32(h, AT_CONTROL_ED, (number & 128 ? 0 : number) | (d->low_speed ? ED_LOW_SPEED : 0) | (ULONG)d->packet << 16);
    h->transfer_error = 0;
    KeInitializeEvent(&h->transferred, NotificationEvent, FALSE);
    put32(h, AT_CONTROL_ED + 8, h->physical + SETUP);
    set(h, COMMAND, COMMAND_CONTROL_FILLED);
    limit.QuadPart = -10000000;
    if (KeWaitForSingleObject(&h->transferred, Executive, KernelMode, FALSE, &limit) == STATUS_TIMEOUT) {
        put32(h, AT_CONTROL_ED, get32(h, AT_CONTROL_ED) | ED_SKIP);
        pause(20);
        h->transfer_error = 15;
    }
    put32(h, AT_CONTROL_ED + 8, h->physical + END);
    if (h->transfer_error)
        return -1;
    left = get32(h, DATA + 4);
    if (length && left)
        length = left - (h->physical + AT_DATA);
    if (in)
        get_bytes(h, data, AT_DATA, length);
    return (int)length;
}

/* ---- The thread: ports. Hub 0 is the root hub. ---- */
static ULONG port_status(HOST *h, ULONG hub, ULONG port) {
    UCHAR s[4];
    if (!hub)
        return reg(h, RH_PORT + 4 * (port - 1));
    if (control(h, hub, 0xa3, 0, 0, port, s, 4) != 4)
        return ~0u;
    return s[0] | s[1] << 8 | s[2] << 16 | s[3] << 24;
}
static void port_acknowledge(HOST *h, ULONG hub, ULONG port, ULONG status) {
    if (!hub)
        set(h, RH_PORT + 4 * (port - 1), status & PORT_CHANGES);
    else
        for (ULONG k = 16; k <= 20; k++)
            if (status >> k & 1)
                control(h, hub, 0x23, 1, k, port, NULL, 0);
}
/* The port's status after a reset, or ~0. */
static ULONG port_reset(HOST *h, ULONG hub, ULONG port) {
    ULONG status = ~0u;
    for (int pulse = 0; pulse < (hub ? 1 : 5); pulse++) { /* a root port resets for 10 ms, a device wants 50 */
        if (!hub)
            set(h, RH_PORT + 4 * (port - 1), PORT_RESET);
        else if (control(h, hub, 0x23, 3, 4, port, NULL, 0) < 0)
            return ~0u;
        for (int wait = 0; wait < 20; wait++) {
            pause(10);
            status = port_status(h, hub, port);
            if (status == ~0u || !(status & PORT_RESET))
                break;
        }
        if (status == ~0u || status & PORT_RESET)
            return ~0u;
        port_acknowledge(h, hub, port, status);
    }
    pause(20);
    return status;
}

/* ---- The thread: devices ---- */
static void remove(HOST *h, ULONG number) {
    UCHAR irql;
    for (ULONG k = 1; k < DEVICES; k++)
        if (h->device[k].used && h->device[k].parent == number)
            remove(h, k);
    KeAcquireSpinLock(&h->lock, &irql);
    for (ULONG n = 0; n < PIPES; n++)
        if (h->pipe[n].used && h->pipe[n].device == number) {
            put32(h, pipe_ed(n), get32(h, pipe_ed(n)) | ED_SKIP);
            let_go(&h->pipe[n]);
            h->pipe[n].used = FALSE;
        }
    link_pipes(h);
    KeReleaseSpinLock(&h->lock, irql);
    pause(20); /* the controller has left the endpoints; what it still reports is ignored */
    h->device[number].used = FALSE;
}
static void open_pipe(HOST *h, const PIPE *like) {
    UCHAR irql;
    ULONG n = 0;
    const DEVICE *d = &h->device[like->device];
    while (n < PIPES && h->pipe[n].used)
        n++;
    if (n == PIPES)
        return;
    KeAcquireSpinLock(&h->lock, &irql);
    h->pipe[n] = *like;
    h->pipe[n].next = 0;
    put32(h, pipe_ed(n), like->device | (ULONG)like->endpoint << 7 | ED_IN | (d->low_speed ? ED_LOW_SPEED : 0) |
                                 (ULONG)like->size << 16);
    put32(h, pipe_ed(n) + 8, h->physical + pipe_td(n, 0));
    arm(h, n);
    h->pipe[n].used = TRUE;
    link_pipes(h);
    KeReleaseSpinLock(&h->lock, irql);
}
static void set_leds(HOST *h, const PIPE *p) {
    UCHAR on = (UCHAR)((h->leds & 2) >> 1 | (h->leds & 4) >> 1 | (h->leds & 1) << 2); /* NT: scroll, num, caps */
    control(h, p->device, 0x21, 9, 0x200, p->interface, &on, 1);
}
static BOOLEAN open_hub(HOST *h, ULONG number) {
    UCHAR s[9];
    DEVICE *d = &h->device[number];
    if (control(h, number, 0xa0, 6, 0x2900, 0, s, 9) < 7)
        return FALSE;
    d->ports = s[2] > 15 ? 15 : s[2];
    for (ULONG k = 1; k <= d->ports; k++)
        control(h, number, 0x23, 3, 8, k, NULL, 0);
    pause(s[5] * 2 + 20);
    return TRUE;
}
/* One interrupt endpoint of a new device: what is it for? */
static void open_endpoint(HOST *h, ULONG number, const UCHAR *interface, ULONG report_length, const UCHAR *endpoint) {
    static PIPE empty;
    PIPE p = empty;
    int n;
    p.device = (UCHAR)number;
    p.interface = interface[2];
    p.endpoint = endpoint[2] & 15;
    p.size = endpoint[5] || endpoint[4] > REPORT ? REPORT : endpoint[4];
    if (!p.size)
        return;
    if (interface[5] == 9) {
        p.kind = HUB;
        p.changed = TRUE;
        if (!open_hub(h, number))
            return;
    } else if (interface[5] != 3)
        return;
    else if (interface[6] == 1 && interface[7] == 1) {
        p.kind = KEYBOARD;
        p.size = 8;
        control(h, number, 0x21, 11, 0, p.interface, NULL, 0); /* the boot protocol */
        control(h, number, 0x21, 10, 0, p.interface, NULL, 0); /* only changes */
        set_leds(h, &p);
    } else {
        p.kind = POINTER;
        n = control(h, number, 0x81, 6, 0x2200, p.interface, h->data, report_length > TRANSFER ? TRANSFER : report_length);
        if (n > 0 && hid_parse(h->data, n, &p.pointer)) {
            if (interface[6] == 1)
                control(h, number, 0x21, 11, 1, p.interface, NULL, 0);
        } else if (interface[6] == 1 && interface[7] == 2) {
            hid_boot_mouse(&p.pointer);
            control(h, number, 0x21, 11, 0, p.interface, NULL, 0);
        } else
            return;
        control(h, number, 0x21, 10, 0, p.interface, NULL, 0);
    }
    open_pipe(h, &p);
}
/* A device that was just reset, at address 0: gives it an address and opens what we can use of it. */
static BOOLEAN configure(HOST *h, ULONG number) {
    UCHAR *c = h->config;
    const UCHAR *interface = NULL;
    int length, report_length = 0;
    if (control(h, number | 128, 0x80, 6, 0x100, 0, c, 8) < 8 || !c[7])
        return FALSE;
    h->device[number].packet = c[7];
    if (control(h, number | 128, 0, 5, number, 0, NULL, 0) < 0)
        return FALSE;
    pause(10);
    if (control(h, number, 0x80, 6, 0x200, 0, c, 9) < 9)
        return FALSE;
    length = c[2] | c[3] << 8;
    length = control(h, number, 0x80, 6, 0x200, 0, c, length > TRANSFER ? TRANSFER : (ULONG)length);
    if (length < 9 || control(h, number, 0, 9, c[5], 0, NULL, 0) < 0)
        return FALSE;
    for (int i = 0; i + 2 <= length && c[i] >= 2 && i + c[i] <= length; i += c[i]) {
        if (c[i + 1] == 4 && c[i] >= 9) {
            interface = c[i + 3] ? NULL : c + i; /* not an alternate setting */
            report_length = 0;
        } else if (c[i + 1] == 0x21 && c[i] >= 9)
            report_length = c[i + 7] | c[i + 8] << 8;
        else if (c[i + 1] == 5 && c[i] >= 7 && interface && c[i + 2] & 128 && (c[i + 3] & 3) == 3)
            open_endpoint(h, number, interface, (ULONG)report_length, c + i);
    }
    return TRUE;
}
static void attach(HOST *h, ULONG hub, ULONG port) {
    ULONG number = 1, status;
    DEVICE *d;
    while (number < DEVICES && h->device[number].used)
        number++;
    for (int attempt = 0; number < DEVICES && attempt < 3; attempt++) {
        pause(100); /* the plug settles */
        status = port_reset(h, hub, port);
        if (status == ~0u || !(status & PORT_CONNECTED))
            return;
        if (!(status & PORT_ENABLED))
            continue;
        d = &h->device[number];
        memset(d, 0, sizeof *d);
        d->used = TRUE;
        d->low_speed = !!(status & PORT_LOW_SPEED);
        d->packet = 8;
        d->parent = (UCHAR)hub;
        d->port = (UCHAR)port;
        if (configure(h, number))
            return;
        remove(h, number);
    }
    h->device[hub].bad |= 1u << port;
}
static void check_ports(HOST *h, ULONG hub) {
    for (ULONG port = 1; port <= h->device[hub].ports; port++) {
        ULONG child = 1, status = port_status(h, hub, port);
        if (status == ~0u)
            return;
        port_acknowledge(h, hub, port, status);
        while (child < DEVICES && !(h->device[child].used && h->device[child].parent == hub && h->device[child].port == port))
            child++;
        if (status & PORT_CONNECTED << 16 || !(status & PORT_CONNECTED))
            h->device[hub].bad &= ~(1u << port);
        if (child < DEVICES) {
            if (!(status & PORT_CONNECTED << 16) && (status & (PORT_CONNECTED | PORT_ENABLED)) == (PORT_CONNECTED | PORT_ENABLED))
                continue;
            remove(h, child);
        }
        if (status & PORT_CONNECTED && !(h->device[hub].bad >> port & 1))
            attach(h, hub, port);
    }
}
/* An endpoint that stopped with an error: again, and after some failures its device starts over. */
static void recover(HOST *h, ULONG n) {
    PIPE *p = &h->pipe[n];
    ULONG number = p->device;
    UCHAR irql;
    if (++p->errors > 5) {
        remove(h, number);
        return;
    }
    pause(50);
    if (control(h, number, 2, 1, 0, p->endpoint | 128u, NULL, 0) < 0) {
        KeSetEvent(&h->wake, 0, FALSE);
        return;
    }
    KeAcquireSpinLock(&h->lock, &irql);
    p->error = 0;
    put32(h, pipe_ed(n) + 8, h->physical + pipe_td(n, p->next)); /* not halted, DATA0 */
    arm(h, n);
    KeReleaseSpinLock(&h->lock, irql);
}
static void start(HOST *h) {
    ULONG interval = reg(h, FM_INTERVAL) & 0x3fff;
    UCHAR irql;
    if (interval < 0x2000)
        interval = 0x2edf;
    set(h, INT_DISABLE, ~0u);
    set(h, CONTROL, 0); /* the bus in reset: whatever the firmware left there forgets its address */
    pause(50);
    KeAcquireSpinLock(&h->lock, &irql); /* from the reset to CONTROL_RUN there are 2 ms */
    set(h, COMMAND, COMMAND_RESET);
    for (int i = 0; i < 30 && reg(h, COMMAND) & COMMAND_RESET; i++)
        KeStallExecutionProcessor(1);
    for (ULONG i = 0; i < DMA_BYTES; i += 4)
        put32(h, i, 0);
    put32(h, AT_CONTROL_ED, ED_SKIP);
    put32(h, AT_CONTROL_ED + 4, h->physical + AT_CONTROL_TD + 48);
    put32(h, AT_CONTROL_ED + 8, h->physical + AT_CONTROL_TD + 48);
    set(h, HCCA, h->physical + AT_HCCA);
    set(h, CONTROL_HEAD, h->physical + AT_CONTROL_ED);
    set(h, CONTROL_CURRENT, 0);
    set(h, BULK_HEAD, 0);
    set(h, BULK_CURRENT, 0);
    set(h, FM_INTERVAL, (~reg(h, FM_INTERVAL) & INT_MASTER) | (interval - 210) * 6 / 7 << 16 | interval);
    set(h, PERIODIC_START, interval * 9 / 10);
    set(h, LS_THRESHOLD, 0x628);
    set(h, CONTROL, CONTROL_RUN);
    set(h, INT_STATUS, ~0u);
    h->fatal = FALSE;
    set(h, INT_ENABLE, INT_USED | (h->interrupt ? INT_MASTER : 0));
    KeReleaseSpinLock(&h->lock, irql);
    memset(&h->device[0], 0, sizeof h->device[0]);
    h->device[0].ports = reg(h, RH_DESCRIPTOR) & 15;
    set(h, RH_STATUS, 0x10000); /* power, for all ports together or one by one */
    for (ULONG k = 0; k < h->device[0].ports; k++)
        set(h, RH_PORT + 4 * k, PORT_POWER);
    pause((int)(reg(h, RH_DESCRIPTOR) >> 24) * 2 + 20);
}
static void run(void *context) {
    HOST *h = context;
    LARGE_INTEGER limit;
    start(h);
    KeQuerySystemTime(&h->then);
    again(h);
    for (;;) {
        if (h->fatal) {
            for (ULONG k = 1; k < DEVICES; k++)
                if (h->device[k].used)
                    remove(h, k);
            pause(1000);
            start(h);
        }
        check_ports(h, 0);
        for (ULONG n = 0; n < PIPES; n++) {
            PIPE *p = &h->pipe[n];
            if (p->used && p->error)
                recover(h, n);
            if (p->used && p->kind == HUB && p->changed) {
                p->changed = FALSE;
                check_ports(h, p->device);
            }
        }
        if (h->leds != leds) {
            h->leds = leds;
            for (ULONG n = 0; n < PIPES; n++)
                if (h->pipe[n].used && h->pipe[n].kind == KEYBOARD)
                    set_leds(h, &h->pipe[n]);
        }
        limit.QuadPart = -5000000;
        KeWaitForSingleObject(&h->wake, Executive, KernelMode, FALSE, &limit);
    }
}

/* ---- What NT asks a port driver ---- */
enum {
    QUERY_ATTRIBUTES = 0x0000, SET_TYPEMATIC = 0x0004, SET_INDICATORS = 0x0008, QUERY_TYPEMATIC = 0x0020, QUERY_INDICATORS = 0x0040,
    QUERY_TRANSLATION = 0x0080, CONNECT = 0x0203, ENABLE = 0x0803, DISABLE = 0x1003,
}; /* the function and method of IOCTL_KEYBOARD_*, IOCTL_MOUSE_* and IOCTL_INTERNAL_* */
static NTSTATUS answer(PORT *port, IRP *irp, IO_STACK_LOCATION *s) {
    static const struct {
        UCHAR type, subtype;
        USHORT mode, function_keys, indicators, keys, pad;
        ULONG queue;
        USHORT minimum[3], maximum[3];
    } keyboard = {4, 0, 1, 12, 3, 101, 0, 100, {0, 2, 250}, {0, 30, 1000}};
    static const struct {
        USHORT identifier, buttons, rate, pad;
        ULONG queue;
    } mouse = {0x100 /* a wheel mouse */, 3, 125, 0, 100};
    static const USHORT translation[7] = {3, 0x3a, 4, 0x45, 2, 0x46, 1};
    USHORT now[3] = {0, 0, 0}, *in = irp->SystemBuffer;
    const void *out = NULL;
    ULONG code = s->Parameters.DeviceIoControl.IoControlCode, size = 0, given = s->Parameters.DeviceIoControl.InputBufferLength;
    if (code >> 16 != (port->keyboard ? FILE_DEVICE_KEYBOARD : FILE_DEVICE_MOUSE))
        return STATUS_INVALID_DEVICE_REQUEST;
    code &= 0xffff;
    if (s->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL)
        switch (code) { /* from the class driver only */
        case CONNECT:
            if (port->to.service)
                return (NTSTATUS)0xC0000043; /* STATUS_SHARING_VIOLATION */
            if (given < sizeof port->to)
                return STATUS_INVALID_PARAMETER;
            port->to = *(CONNECTION *)s->Parameters.Argument[3];
            return STATUS_SUCCESS;
        case ENABLE:
            InterlockedIncrement(&port->enabled);
            return STATUS_SUCCESS;
        case DISABLE:
            InterlockedDecrement(&port->enabled);
            return STATUS_SUCCESS;
        }
    if (code == QUERY_ATTRIBUTES) {
        out = port->keyboard ? (const void *)&keyboard : &mouse;
        size = port->keyboard ? sizeof keyboard : sizeof mouse;
    } else if (!port->keyboard)
        return STATUS_INVALID_DEVICE_REQUEST;
    else
        switch (code) {
        case SET_TYPEMATIC:
            if (given < 6)
                return STATUS_INVALID_PARAMETER;
            repeat_ms = in[1] < 2 ? 500 : in[1] > 30 ? 33 : 1000u / in[1];
            repeat_delay = in[2] < 250 ? 250 : in[2] > 1000 ? 1000 : in[2];
            return STATUS_SUCCESS;
        case SET_INDICATORS:
            if (given < 4)
                return STATUS_INVALID_PARAMETER;
            leds = in[1] & 7;
            for (HOST *h = hosts; h; h = h->other)
                KeSetEvent(&h->wake, 0, FALSE);
            return STATUS_SUCCESS;
        case QUERY_TYPEMATIC:
            now[1] = (USHORT)(1000 / repeat_ms);
            now[2] = (USHORT)repeat_delay;
            out = now;
            size = 6;
            break;
        case QUERY_INDICATORS:
            now[1] = (USHORT)leds;
            out = now;
            size = 4;
            break;
        case QUERY_TRANSLATION:
            out = translation;
            size = sizeof translation;
            break;
        default:
            return STATUS_INVALID_DEVICE_REQUEST;
        }
    if (s->Parameters.DeviceIoControl.OutputBufferLength < size)
        return STATUS_BUFFER_TOO_SMALL;
    RtlMoveMemory(irp->SystemBuffer, out, size);
    irp->IoStatus.Information = size;
    return STATUS_SUCCESS;
}
static NTSTATUS dispatch(DEVICE_OBJECT *device, IRP *irp) {
    IO_STACK_LOCATION *s = irp->CurrentStackLocation;
    NTSTATUS status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL || s->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL)
        status = answer(device->DeviceExtension, irp, s);
    irp->IoStatus.Status = status;
    IofCompleteRequest(irp, 0);
    return status;
}

/* ---- Finding the controllers ---- */
static HOST *find(ULONG bus, ULONG slot) {
    ULONG pci[16];
    USHORT command;
    UCHAR line, irql = 0;
    ULONG vector, affinity = 0;
    HOST *h;
    if (HalGetBusData(PCIConfiguration, bus, slot, pci, sizeof pci) < sizeof pci || pci[2] >> 8 != 0x0c0310 || !(pci[4] & ~15u))
        return NULL;
    h = ExAllocatePool(0, sizeof *h);
    if (!h)
        return NULL;
    RtlZeroMemory(h, sizeof *h);
    h->regs = (*__imp_MmMapIoSpace)(pci[4] & ~15u, 0, 4096, FALSE);
    h->dma = (*__imp_MmAllocateContiguousMemory)(DMA_BYTES, 0, ~0u, 0);
    if (!h->regs || !h->dma) {
        if (h->regs)
            MmUnmapIoSpace(h->regs, 4096);
        if (h->dma)
            MmFreeContiguousMemory(h->dma);
        ExFreePool(h);
        return NULL;
    }
    h->physical = MmGetPhysicalAddress(h->dma).LowPart;
    KeInitializeEvent(&h->wake, SynchronizationEvent, FALSE);
    KeInitializeEvent(&h->transferred, NotificationEvent, FALSE);
    KeInitializeDpc(&h->dpc, finished, h);
    KeInitializeDpc(&h->tick_dpc, tick, h);
    KeInitializeTimer(&h->tick);
    command = (USHORT)(pci[1] | 6); /* memory, bus master */
    HalSetBusDataByOffset(PCIConfiguration, bus, slot, &command, 4, 2);
    set(h, INT_DISABLE, ~0u);
    line = (UCHAR)pci[15];
    vector = line && line != 255 ? HalGetInterruptVector(PCIBus, bus, line, line, &irql, &affinity) : 0;
    if (vector && !NT_SUCCESS(IoConnectInterrupt(&h->interrupt, interrupt, h, NULL, vector, irql, irql, 0, TRUE, affinity, FALSE)))
        h->interrupt = NULL;
    return h;
}
/* \Device\NAMEn, for the first n that is free. */
static PORT *create(DRIVER_OBJECT *driver, UNICODE_STRING *service_key, BOOLEAN is_keyboard) {
    WCHAR name[] = L"\\Device\\KeyboardPort0", *digit = name + 20;
    UNICODE_STRING string;
    DEVICE_OBJECT *device;
    NTSTATUS status;
    PORT *port;
    if (!is_keyboard) {
        RtlMoveMemory(name + 8, L"PointerPort0", 13 * sizeof(WCHAR));
        digit = name + 19;
    }
    do {
        RtlInitUnicodeString(&string, name);
        status = IoCreateDevice(driver, sizeof(PORT), &string, is_keyboard ? FILE_DEVICE_KEYBOARD : FILE_DEVICE_MOUSE, 0, FALSE,
                                &device);
    } while (!NT_SUCCESS(status) && ++*digit < '8');
    if (!NT_SUCCESS(status))
        return NULL;
    device->Flags |= DO_BUFFERED_IO;
    port = device->DeviceExtension;
    RtlZeroMemory(port, sizeof *port);
    port->keyboard = is_keyboard;
    RtlWriteRegistryValue(RTL_REGISTRY_DEVICEMAP, is_keyboard ? L"KeyboardPort" : L"PointerPort", name, REG_SZ, service_key->Buffer,
                          service_key->Length);
    return port;
}
NTSTATUS DriverEntry(DRIVER_OBJECT *driver, UNICODE_STRING *registry_path) {
    HOST *h;
    void *thread;
    for (ULONG bus = 0; bus < 4; bus++)
        for (ULONG slot = 0; slot < 32; slot++)
            if ((h = find(bus, slot))) {
                h->other = hosts;
                hosts = h;
            }
    if (!hosts)
        return STATUS_NO_SUCH_DEVICE;
    keyboard_port = create(driver, registry_path, TRUE);
    pointer_port = create(driver, registry_path, FALSE);
    if (!keyboard_port || !pointer_port) /* eight others: hardly. The driver stays, as its interrupts do. */
        return STATUS_SUCCESS;
    driver->MajorFunction[IRP_MJ_CREATE] = driver->MajorFunction[IRP_MJ_CLOSE] = driver->MajorFunction[IRP_MJ_FLUSH] = dispatch;
    driver->MajorFunction[IRP_MJ_CLEANUP] = driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = dispatch;
    driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = dispatch;
    for (h = hosts; h; h = h->other)
        if (NT_SUCCESS(PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, run, h)))
            ZwClose(thread);
    return STATUS_SUCCESS;
}
