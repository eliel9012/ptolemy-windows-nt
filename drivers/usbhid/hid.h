/* USB HID reports to what Windows NT's keyboard and mouse class drivers take. No kernel calls: tests/hid_test.c runs it
 * on the host. */
#ifndef HID_H
#define HID_H

/* ---- Keyboard: boot reports (modifiers, 0, six usages) to scan codes of set 1 ---- */
enum { KEY_BREAK = 1, KEY_E0 = 2, KEY_E1 = 4 };
enum { USAGE_BACKSPACE = 0x2a, USAGE_PRINT = 0x46, USAGE_PAUSE = 0x48, USAGE_MODIFIERS = 0xe0 };
enum { E0 = 0x100 };
static const unsigned short hid_scan[0xe8] = {
    [0x04] = 0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,           /* a..m */
    0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c,                    /* n..z */
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,                                      /* 1..0 */
    0x1c, 0x01, 0x0e, 0x0f, 0x39, 0x0c, 0x0d, 0x1a, 0x1b, 0x2b, 0x2b, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3a,
    0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,                          /* F1..F12 */
    E0 | 0x37, 0x46, 0x45, E0 | 0x52, E0 | 0x47, E0 | 0x49, E0 | 0x53, E0 | 0x4f, E0 | 0x51,         /* PrtSc..PgDn */
    E0 | 0x4d, E0 | 0x4b, E0 | 0x50, E0 | 0x48,                                                      /* arrows */
    0x45, E0 | 0x35, 0x37, 0x4a, 0x4e, E0 | 0x1c, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48, 0x49, 0x52, 0x53,
    0x56, E0 | 0x5d, 0, 0x59,                                                                        /* 102nd, menu, keypad = */
    E0 | 0x37, 0x46, 0x45,                     /* a Mac's F13..F15 are where a PC has PrtSc, Scroll Lock and Pause */
    0x67, 0x68, 0x69, 0x6a,                                                                          /* F16..F19 */
    [0x75] = E0 | 0x52,                                                                              /* a Mac's Help: Insert */
    [0x85] = 0x7e, 0, 0x73, 0x70, 0x7d, 0x79, 0x7b,                 /* keypad comma; ABNT and Japanese keys */
    [0xe0] = 0x1d, 0x2a, 0x38, E0 | 0x5b, E0 | 0x1d, 0x36, E0 | 0x38, E0 | 0x5c,
};
typedef void HID_KEY(void *to, unsigned scan, unsigned flags);
typedef struct {
    unsigned char held[8]; /* the last report */
    unsigned char delete;  /* Ctrl+Alt+Backspace went out as Ctrl+Alt+Del: small Mac keyboards have no Del key */
    unsigned char repeat;  /* the usage that repeats, or 0 */
} HID_KEYS;

static void hid_key(HID_KEYS *k, unsigned usage, int down, HID_KEY *key, void *to) {
    unsigned scan = usage < 0xe8 ? hid_scan[usage] : 0, up = down ? 0 : KEY_BREAK;
    if (usage == USAGE_PAUSE || usage == 0x6a) {
        if (k->held[0] & 0x11) { /* with Ctrl it is Break */
            key(to, 0x46, KEY_E0 | up);
            return;
        }
        key(to, 0x1d, KEY_E1 | up);
    }
    if (usage == USAGE_BACKSPACE && (k->delete || (down && k->held[0] & 0x11 && k->held[0] & 0x44))) {
        k->delete = (unsigned char)down;
        scan = E0 | 0x53;
    }
    if (scan)
        key(to, scan & 0xff, (scan & E0 ? KEY_E0 : 0) | up);
}
static int hid_holds(const unsigned char *report, unsigned usage) {
    for (int i = 2; i < 8; i++)
        if (report[i] == usage)
            return 1;
    return 0;
}
/* Tells what changed since the last report. TRUE when the key to repeat changed. */
static int hid_keyboard(HID_KEYS *k, const unsigned char report[8], HID_KEY *key, void *to) {
    unsigned char old[8], before = k->repeat;
    if (report[2] == 1) /* more keys than fit: wait for a report that tells */
        return 0;
    for (int i = 0; i < 8; i++)
        old[i] = k->held[i];
    for (int i = 2; i < 8; i++)
        if (old[i] > 3 && !hid_holds(report, old[i])) {
            hid_key(k, old[i], 0, key, to);
            if (k->repeat == old[i])
                k->repeat = 0;
        }
    k->held[0] = report[0];
    for (int i = 0; i < 8; i++)
        if ((old[0] ^ report[0]) >> i & 1)
            hid_key(k, USAGE_MODIFIERS + i, report[0] >> i & 1, key, to);
    for (int i = 2; i < 8; i++) {
        k->held[i] = report[i];
        if (report[i] > 3 && !hid_holds(old, report[i])) {
            hid_key(k, report[i], 1, key, to);
            k->repeat = report[i] == USAGE_PAUSE ? 0 : report[i];
        }
    }
    return k->repeat != before;
}

/* ---- Pointer: where a report descriptor puts the buttons, X, Y and the wheel ---- */
typedef struct {
    unsigned short at;    /* bit in the report, its ID included */
    unsigned char bits;   /* 0: the device has none */
    unsigned char absolute;
    int low, high;
} HID_FIELD;
typedef struct {
    unsigned char id; /* the report's, or 0 */
    HID_FIELD button[5], x, y, wheel;
} HID_POINTER;

static int hid_item(const unsigned char *p, int n, int is_signed) {
    unsigned v = 0;
    for (int i = 0; i < n; i++)
        v |= (unsigned)p[i] << 8 * i;
    if (is_signed && n && n < 4 && v >> (8 * n - 1))
        v |= ~0u << 8 * n;
    return (int)v;
}
/* FALSE when the descriptor has no X and Y of a mouse or pointer. */
static int hid_parse(const unsigned char *d, int length, HID_POINTER *out) {
    struct {
        unsigned page, size, count, id;
        int low, high;
    } g = {0}, stack[4];
    unsigned usage[16], usages = 0, lowest = 0, highest = 0, at[16] = {0}, depth = 0, inside = 0, collections = 0;
    unsigned char ids[16] = {0};
    for (unsigned i = 0; i < sizeof *out; i++)
        ((unsigned char *)out)[i] = 0;
    for (int i = 0; i < length;) {
        unsigned head = d[i++], n = head & 3, slot = 0;
        if (head == 0xfe) { /* a long item */
            if (i >= length)
                break;
            i += 2 + d[i];
            continue;
        }
        n = n == 3 ? 4 : n;
        if (i + (int)n > length)
            break;
        unsigned v = (unsigned)hid_item(d + i, (int)n, 0);
        int s = hid_item(d + i, (int)n, 1);
        i += (int)n;
        switch (head & 0xfc) {
        case 0x04: g.page = v; break;
        case 0x14: g.low = s; break;
        case 0x24: g.high = s; break;
        case 0x74: g.size = v; break;
        case 0x84: g.id = v; break;
        case 0x94: g.count = v; break;
        case 0xa4:
            if (depth < 4)
                stack[depth++] = g;
            break;
        case 0xb4:
            if (depth)
                g = stack[--depth];
            break;
        case 0x08:
            v = n == 4 ? v : g.page << 16 | v;
            if (usages < 16)
                usage[usages++] = v;
            break;
        case 0x18: lowest = n == 4 ? v : g.page << 16 | v; break;
        case 0x28: highest = n == 4 ? v : g.page << 16 | v; break;
        case 0xa0: /* a mouse (or pointer) application, and everything in it */
            collections++;
            if (v == 1 && usages && (usage[0] == 0x10002 || usage[0] == 0x10001) && !inside)
                inside = collections;
            break;
        case 0xc0:
            if (inside == collections)
                inside = 0;
            collections -= !!collections;
            break;
        case 0x80:
            while (slot < 15 && ids[slot] != g.id && ids[slot])
                slot++;
            ids[slot] = (unsigned char)g.id;
            if (g.count > 1024 || g.size > 1024)
                return 0;
            for (unsigned k = 0; k < g.count; k++, at[slot] += g.size) {
                unsigned u = usages ? usage[k < usages ? k : usages - 1] : lowest && lowest + k <= highest ? lowest + k : 0;
                HID_FIELD *f = u == 0x10030                       ? &out->x
                               : u == 0x10031                     ? &out->y
                               : u == 0x10038                     ? &out->wheel
                               : u > 0x90000 && u <= 0x90005      ? &out->button[u - 0x90001]
                                                                  : 0;
                if (!inside || !f || v & 1 || f->bits || !g.size || g.size > 32 || (out->id && out->id != g.id))
                    continue;
                f->at = (unsigned short)(at[slot] + (g.id ? 8 : 0));
                f->bits = (unsigned char)g.size;
                f->absolute = !(v & 4);
                f->low = g.low;
                f->high = g.high;
                out->id = (unsigned char)g.id;
            }
            break;
        }
        if (!(head & 0x0c)) /* a main item uses up the local ones */
            usages = lowest = highest = 0;
    }
    return out->x.bits && out->y.bits;
}
static int hid_field(const HID_FIELD *f, const unsigned char *report, int length) {
    unsigned v = 0;
    if (!f->bits || f->at + f->bits > length * 8)
        return 0;
    for (unsigned i = 0; i < f->bits; i++)
        v |= (unsigned)(report[(f->at + i) >> 3] >> ((f->at + i) & 7) & 1) << i;
    if (f->low < 0 && f->bits < 32 && v >> (f->bits - 1))
        v |= ~0u << f->bits;
    return (int)v;
}
/* 0..65535 across the screen. */
static int hid_scale(const HID_FIELD *f, int v) {
    unsigned range = (unsigned)f->high - (unsigned)f->low, part;
    if (v <= f->low || !range)
        return 0;
    if (v >= f->high)
        return 65535;
    part = (unsigned)v - (unsigned)f->low;
    while (range > 65535)
        range >>= 1, part >>= 1;
    return (int)(part * 65535u / range);
}
typedef struct {
    int absolute, x, y, wheel;
    unsigned buttons; /* bit 0 left, 1 right, 2 middle, 3 and 4 the others */
} HID_MOTION;
static int hid_pointer(const HID_POINTER *p, const unsigned char *report, int length, HID_MOTION *m) {
    if (length < 1 || (p->id && report[0] != p->id))
        return 0;
    m->absolute = p->x.absolute;
    m->x = hid_field(&p->x, report, length);
    m->y = hid_field(&p->y, report, length);
    if (m->absolute) {
        m->x = hid_scale(&p->x, m->x);
        m->y = hid_scale(&p->y, m->y);
    }
    m->wheel = hid_field(&p->wheel, report, length);
    m->buttons = 0;
    for (int i = 0; i < 5; i++)
        m->buttons |= (unsigned)(hid_field(&p->button[i], report, length) & 1) << i;
    return 1;
}
/* The boot protocol's three bytes, for a mouse whose descriptor makes no sense to hid_parse. */
static void hid_boot_mouse(HID_POINTER *p) {
    static const HID_POINTER boot = {0,
                                     {{0, 1, 1, 0, 1}, {1, 1, 1, 0, 1}, {2, 1, 1, 0, 1}},
                                     {8, 8, 0, -127, 127},
                                     {16, 8, 0, -127, 127},
                                     {0}};
    for (unsigned i = 0; i < sizeof boot; i++)
        ((unsigned char *)p)[i] = ((const unsigned char *)&boot)[i];
}
#endif
