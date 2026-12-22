/* inputtest.exe: shows what NT makes of the keyboard and mouse: each key message (virtual key, scan code, extended), button
 * and wheel step, newest at the bottom. Close it with Alt+F4. */
#include "ntppc.h"
typedef struct {
    ULONG style;
    void *proc;
    LONG extra[2];
    void *instance, *icon, *cursor, *background;
    const char *menu, *name;
} WNDCLASS;
typedef struct {
    void *window;
    ULONG message, w, l, time;
    LONG x, y;
} MSG;
#define F(name) (*__imp_##name)
NTIMPORT(void *, GetModuleHandleA, (const char *));
NTIMPORT(void, ExitProcess, (ULONG));
NTIMPORT(ULONG, RegisterClassA, (const WNDCLASS *));
NTIMPORT(void *, CreateWindowExA, (ULONG, const char *, const char *, ULONG, LONG, LONG, LONG, LONG, void *, void *, void *, void *));
NTIMPORT(LONG, DefWindowProcA, (void *, ULONG, ULONG, LONG));
NTIMPORT(ULONG, GetMessageA, (MSG *, void *, ULONG, ULONG));
NTIMPORT(LONG, DispatchMessageA, (const MSG *));
NTIMPORT(void *, GetDC, (void *));
NTIMPORT(LONG, ReleaseDC, (void *, void *));
NTIMPORT(ULONG, BitBlt, (void *, LONG, LONG, LONG, LONG, void *, LONG, LONG, ULONG));
NTIMPORT(ULONG, PatBlt, (void *, LONG, LONG, LONG, LONG, ULONG));
NTIMPORT(ULONG, TextOutA, (void *, LONG, LONG, const char *, LONG));

static char line[64];
static ULONG used;
static void say(const char *s) {
    while (*s && used < sizeof line)
        line[used++] = *s++;
}
static void hex(ULONG v, int digits) {
    while (digits--)
        if (used < sizeof line)
            line[used++] = "0123456789abcdef"[v >> 4 * digits & 15];
    say(" ");
}
static void show(void *w) {
    void *d = F(GetDC)(w);
    F(BitBlt)(d, 0, 0, 400, 560, d, 0, 16, 0x00cc0020);
    F(PatBlt)(d, 0, 544, 400, 16, 0x00ff0062);
    F(TextOutA)(d, 4, 544, line, (LONG)used);
    F(ReleaseDC)(w, d);
    used = 0;
}
static LONG procedure(void *w, ULONG m, ULONG a, LONG b) {
    static const char *const button[] = {"left down", "left up", "left double", "right down", "right up", "right double",
                                         "middle down", "middle up", "middle double"};
    if (m == 2)
        F(ExitProcess)(0);
    if ((m & ~5u) == 0x100) { /* WM_KEYDOWN, WM_KEYUP and the two of Alt */
        say(m & 1 ? "key up " : "key down ");
        hex(a, 2);
        hex((ULONG)b >> 16 & 0xff, 2);
        if (b >> 24 & 1)
            say("extended ");
        if (!(m & 1) && b >> 30 & 1)
            say("again");
        show(w);
    } else if (m >= 0x201 && m <= 0x209) {
        say(button[m - 0x201]);
        show(w);
    } else if (m == 0x20a) {
        say("wheel ");
        hex(a >> 16, 4);
        show(w);
    }
    return F(DefWindowProcA)(w, m, a, b);
}
void DriverEntry(void) {
    void *instance = F(GetModuleHandleA)(NULL);
    WNDCLASS c = {.proc = procedure, .instance = instance, .name = "inputtest", .background = (void *)6};
    MSG m;
    F(RegisterClassA)(&c);
    F(CreateWindowExA)(8, "inputtest", "Teclado e mouse", 0x10ca0000, 580, 100, 420, 600, NULL, NULL, instance, NULL);
    while (F(GetMessageA)(&m, NULL, 0, 0))
        F(DispatchMessageA)(&m);
    F(ExitProcess)(0);
}
