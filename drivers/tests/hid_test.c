/* cc -Wall -Wextra -fsanitize=address,undefined tests/hid_test.c -o /tmp/hid_test && /tmp/hid_test */
#include "../usbhid/hid.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static char log_[4000];
static void key(void *to, unsigned scan, unsigned flags) {
    sprintf(log_ + strlen(log_), "%s%02x%s ", flags & KEY_E1 ? "E1:" : flags & KEY_E0 ? "E0:" : "", scan,
            flags & KEY_BREAK ? "-" : "+");
    (void)to;
}
static HID_KEYS k;
static void keys(const char *want, int modifiers, int a, int b, int c) {
    unsigned char r[8] = {(unsigned char)modifiers, 0, (unsigned char)a, (unsigned char)b, (unsigned char)c};
    log_[0] = 0;
    hid_keyboard(&k, r, key, 0);
    if (strcmp(log_, want))
        printf("want '%s' got '%s'\n", want, log_), exit(1);
}
int main(void) {
    keys("1e+ ", 0, 4, 0, 0);
    keys("30+ ", 0, 4, 5, 0);
    assert(k.repeat == 5);
    keys("", 0, 5, 4, 0); /* the order in the report means nothing */
    keys("30- ", 0, 4, 0, 0);
    assert(!k.repeat);
    keys("", 0, 1, 1, 1); /* roll-over: nothing changes */
    keys("1e- 2a+ E0:4b+ ", 2, 0x50, 0, 0);
    keys("E0:4b- 2a- ", 0, 0, 0, 0);
    keys("1d+ 38+ E0:53+ ", 5, 0x4c, 0, 0);
    keys("E0:53- 1d- 38- ", 0, 0, 0, 0);
    keys("1d+ 38+ E0:53+ ", 5, 0x2a, 0, 0); /* Ctrl+Alt+Backspace */
    keys("1d- 38- ", 0, 0x2a, 0, 0);
    keys("E0:53- ", 0, 0, 0, 0); /* the break of what was pressed */
    keys("0e+ ", 0, 0x2a, 0, 0);
    keys("0e- ", 0, 0, 0, 0);
    keys("E1:1d+ 45+ ", 0, 0x48, 0, 0);
    assert(!k.repeat);
    keys("E1:1d- 45- ", 0, 0, 0, 0);
    keys("73+ 7e+ 56+ ", 0, 0x87, 0x85, 0x64); /* ABNT2: / and ?, keypad ., \ and | */
    keys("73- 7e- 56- ", 0, 0, 0, 0);
    /* the whole table: a few fixed points of its implicit numbering */
    assert(hid_scan[0x1d] == 0x2c && hid_scan[0x27] == 0x0b && hid_scan[0x28] == 0x1c && hid_scan[0x39] == 0x3a);
    assert(hid_scan[0x3a] == 0x3b && hid_scan[0x45] == 0x58 && hid_scan[0x46] == (E0 | 0x37) && hid_scan[0x4e] == (E0 | 0x51));
    assert(hid_scan[0x52] == (E0 | 0x48) && hid_scan[0x53] == 0x45 && hid_scan[0x58] == (E0 | 0x1c) && hid_scan[0x63] == 0x53);
    assert(hid_scan[0x65] == (E0 | 0x5d) && hid_scan[0x67] == 0x59 && hid_scan[0x68] == (E0 | 0x37) && hid_scan[0x6d] == 0x69);
    assert(hid_scan[0x89] == 0x7d && hid_scan[0xe7] == (E0 | 0x5c));

    static const unsigned char mouse[] = {5, 1, 9, 2, 0xa1, 1, 9, 1, 0xa1, 0, 5, 9, 0x19, 1, 0x29, 5, 0x15, 0, 0x25, 1, 0x75, 1,
        0x95, 5, 0x81, 2, 0x75, 3, 0x95, 1, 0x81, 1, 5, 1, 9, 0x30, 9, 0x31, 9, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 8, 0x95, 3,
        0x81, 6, 5, 12, 10, 0x38, 2, 0x15, 0x81, 0x25, 0x7f, 0x75, 8, 0x95, 1, 0x81, 6, 0xc0, 0xc0};
    static const unsigned char tablet[] = {5, 1, 9, 2, 0xa1, 1, 9, 1, 0xa1, 0, 5, 9, 0x19, 1, 0x29, 3, 0x15, 0, 0x25, 1, 0x75, 1,
        0x95, 3, 0x81, 2, 0x75, 5, 0x95, 1, 0x81, 1, 5, 1, 9, 0x30, 9, 0x31, 0x15, 0, 0x26, 0xff, 0x7f, 0x75, 16, 0x95, 2, 0x81,
        2, 9, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 8, 0x95, 1, 0x81, 6, 0xc0, 0xc0};
    /* a wireless receiver's: a keyboard with ID 1, a mouse with ID 2, 16 buttons, 12-bit X and Y */
    static const unsigned char combo[] = {5, 1, 9, 6, 0xa1, 1, 0x85, 1, 0x75, 8, 0x95, 7, 0x81, 0, 0xc0, 5, 1, 9, 2, 0xa1, 1, 0x85, 2,
        9, 1, 0xa1, 0, 5, 9, 0x19, 1, 0x29, 16, 0x15, 0, 0x25, 1, 0x95, 16, 0x75, 1, 0x81, 2, 5, 1, 0x16, 1, 0xf8, 0x26, 0xff, 7,
        0x75, 12, 0x95, 2, 9, 0x30, 9, 0x31, 0x81, 6, 0x15, 0x81, 0x25, 0x7f, 0x75, 8, 0x95, 1, 9, 0x38, 0x81, 6, 0xc0, 0xc0};
    HID_POINTER p;
    HID_MOTION m;
    assert(hid_parse(mouse, sizeof mouse, &p));
    assert(hid_pointer(&p, (const unsigned char[]){5, 0xff, 3, 0x81, 9}, 5, &m));
    assert(!m.absolute && m.x == -1 && m.y == 3 && m.wheel == -127 && m.buttons == 5);
    assert(hid_pointer(&p, (const unsigned char[]){1, 2, 3}, 3, &m) && m.wheel == 0 && m.y == 3); /* a short report */
    assert(hid_parse(tablet, sizeof tablet, &p));
    assert(hid_pointer(&p, (const unsigned char[]){2, 0xff, 0x7f, 0, 0x40, 0xff}, 6, &m));
    assert(m.absolute && m.x == 65535 && m.y == 32768 && m.wheel == -1 && m.buttons == 2);
    assert(hid_parse(combo, sizeof combo, &p) && p.id == 2);
    assert(hid_pointer(&p, (const unsigned char[]){2, 1, 0, 0xfe, 0x2f, 0, 1}, 7, &m));
    assert(m.x == -2 && m.y == 2 && m.wheel == 1 && m.buttons == 1);
    assert(!hid_pointer(&p, (const unsigned char[]){1, 1, 0, 0xfe, 0x2f, 0, 1}, 7, &m));
    static const unsigned char keyboard[] = {5, 1, 9, 6, 0xa1, 1, 5, 7, 0x19, 0xe0, 0x29, 0xe7, 0x75, 1, 0x95, 8, 0x81, 2, 0xc0};
    assert(!hid_parse(keyboard, sizeof keyboard, &p));
    hid_boot_mouse(&p);
    assert(hid_pointer(&p, (const unsigned char[]){2, 0x7f, 0x80}, 3, &m) && m.x == 127 && m.y == -128 && m.buttons == 2);
    srand(1); /* a damaged descriptor must not be read or written past its end */
    for (int n = 0; n < 300000; n++) {
        unsigned char *d = malloc(sizeof combo), r[8];
        int size = 1 + rand() % (int)sizeof combo;
        d = realloc(d, (size_t)size);
        memcpy(d, combo, (size_t)size);
        for (int i = rand() % 6; i--;)
            d[rand() % size] = (unsigned char)rand();
        for (int i = 0; i < 8; i++)
            r[i] = (unsigned char)rand();
        if (hid_parse(d, size, &p))
            hid_pointer(&p, r, 1 + rand() % 8, &m);
        free(d);
    }
    puts("hid: PASS");
}
