/* drawtest.exe: one picture with every kind of drawing that a display driver sees, then the speed of the common ones.
 * The picture must be the same with every driver. Times go to c:\draw.txt; the picture stays until a key is pressed. */
#include "ntppc.h"
typedef struct {
    LONG left, top, right, bottom;
} RECT;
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
typedef struct {
    ULONG size;
    LONG width, height;
    USHORT planes, bits;
    ULONG compression, image, x, y, used, important;
    ULONG colours[256];
} BITMAPINFO;
#define IMPORT(ret, name, args) NTIMPORT(ret, name, args)
#define F(name) (*__imp_##name)
IMPORT(void *, GetModuleHandleA, (const char *));
IMPORT(void, ExitProcess, (ULONG));
IMPORT(ULONG, GetTickCount, (void));
IMPORT(void *, CreateFileA, (const char *, ULONG, ULONG, void *, ULONG, ULONG, void *));
IMPORT(ULONG, WriteFile, (void *, const void *, ULONG, ULONG *, void *));
IMPORT(ULONG, CloseHandle, (void *));
IMPORT(ULONG, RegisterClassA, (const WNDCLASS *));
IMPORT(void *, CreateWindowExA, (ULONG, const char *, const char *, ULONG, LONG, LONG, LONG, LONG, void *, void *, void *, void *));
IMPORT(LONG, DefWindowProcA, (void *, ULONG, ULONG, LONG));
IMPORT(ULONG, GetMessageA, (MSG *, void *, ULONG, ULONG));
IMPORT(LONG, DispatchMessageA, (const MSG *));
IMPORT(ULONG, UpdateWindow, (void *));
IMPORT(LONG, ShowCursor, (ULONG));
IMPORT(void *, GetDC, (void *));
IMPORT(ULONG, FillRect, (void *, const RECT *, void *));
IMPORT(ULONG, GdiFlush, (void));
IMPORT(ULONG, BitBlt, (void *, LONG, LONG, LONG, LONG, void *, LONG, LONG, ULONG));
IMPORT(ULONG, PatBlt, (void *, LONG, LONG, LONG, LONG, ULONG));
IMPORT(ULONG, StretchBlt, (void *, LONG, LONG, LONG, LONG, void *, LONG, LONG, LONG, LONG, ULONG));
IMPORT(ULONG, StretchDIBits, (void *, LONG, LONG, LONG, LONG, LONG, LONG, LONG, LONG, const void *, const BITMAPINFO *, ULONG, ULONG));
IMPORT(void *, CreateCompatibleDC, (void *));
IMPORT(void *, CreateCompatibleBitmap, (void *, LONG, LONG));
IMPORT(void *, CreateBitmap, (LONG, LONG, ULONG, ULONG, const void *));
IMPORT(void *, CreateSolidBrush, (ULONG));
IMPORT(void *, CreateHatchBrush, (ULONG, ULONG));
IMPORT(void *, CreatePatternBrush, (void *));
IMPORT(void *, CreatePen, (ULONG, LONG, ULONG));
IMPORT(void *, SelectObject, (void *, void *));
IMPORT(ULONG, DeleteObject, (void *));
IMPORT(ULONG, SetTextColor, (void *, ULONG));
IMPORT(ULONG, SetBkColor, (void *, ULONG));
IMPORT(ULONG, SetBkMode, (void *, ULONG));
IMPORT(ULONG, SetROP2, (void *, ULONG));
IMPORT(ULONG, SetBrushOrgEx, (void *, LONG, LONG, void *));
IMPORT(ULONG, TextOutA, (void *, LONG, LONG, const char *, LONG));
IMPORT(ULONG, ExtTextOutA, (void *, LONG, LONG, ULONG, const RECT *, const char *, ULONG, const LONG *));
IMPORT(void *, CreateFontA, (LONG, LONG, LONG, LONG, LONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, const char *));
IMPORT(ULONG, MoveToEx, (void *, LONG, LONG, void *));
IMPORT(ULONG, LineTo, (void *, LONG, LONG));
IMPORT(ULONG, Ellipse, (void *, LONG, LONG, LONG, LONG));
IMPORT(void *, CreateEllipticRgn, (LONG, LONG, LONG, LONG));
IMPORT(void *, CreateRectRgn, (LONG, LONG, LONG, LONG));
IMPORT(LONG, CombineRgn, (void *, void *, void *, LONG));
IMPORT(LONG, SelectClipRgn, (void *, void *));

static LONG procedure(void *w, ULONG m, ULONG a, LONG b) {
    if (m == 0x100 || m == 2) /* a key, the end */
        F(ExitProcess)(0);
    return F(DefWindowProcA)(w, m, a, b);
}
static ULONG length(const char *s) {
    ULONG n = 0;
    while (s[n])
        n++;
    return n;
}
static void text(void *d, LONG x, LONG y, const char *s) {
    F(TextOutA)(d, x, y, s, (LONG)length(s));
}
static void fill(void *d, LONG x, LONG y, LONG w, LONG h, ULONG c) {
    RECT r = {x, y, x + w, y + h};
    void *b = F(CreateSolidBrush)(c);
    F(FillRect)(d, &r, b);
    F(DeleteObject)(b);
}
enum { SRCCOPY = 0xcc0020, SRCINVERT = 0x660046, SRCAND = 0x8800c6, SRCPAINT = 0xee0086, NOTSRCCOPY = 0x330008,
       MERGEPAINT = 0xbb0226, PATCOPY = 0xf00021, PATINVERT = 0x5a0049, DSTINVERT = 0x550009, PATPAINT = 0xfb0a09 };
static ULONG picture_bits[64 * 64];
static BITMAPINFO info;

/* A 61 x 47 picture in the given depth, drawn at size w x h. */
static void dib(void *d, LONG x, LONG y, ULONG bits, LONG w, LONG h) {
    ULONG stride = (61 * bits + 31) / 32 * 4;
    UCHAR *p = (UCHAR *)picture_bits;
    info.size = 40;
    info.width = 61;
    info.height = 47;
    info.planes = 1;
    info.bits = (USHORT)bits;
    info.used = bits <= 8 ? 1u << bits : 0;
    for (ULONG i = 0; i < 256; i++)
        info.colours[i] = bits == 1 ? (i ? 0xffe060 : 0x203080) : (i * 0x10305) & 0xffffff;
    for (ULONG j = 0; j < 47; j++)
        for (ULONG i = 0; i < stride; i++)
            p[j * stride + i] = (UCHAR)(bits == 1 ? (j & 4 ? 0xf3 : 0x3c) ^ i * 17 : i * 7 + j * 11 + (i * j >> 3));
    F(StretchDIBits)(d, x, y, w, h, 0, 0, 61, 47, p, &info, 0, SRCCOPY);
}

static void scene(void *d, void *memory) {
    static const USHORT weave[8] = {0x1100, 0xb800, 0x7c00, 0x3a00, 0x1100, 0xa300, 0xc700, 0x8b00}, big[16] = {
            0x8001, 0x4002, 0x2004, 0x1008, 0x0810, 0x0420, 0x0240, 0x0180, 0x0180, 0x0240, 0x0420, 0x0810, 0x1008, 0x2004, 0x4002, 0x8001};
    static const LONG gaps[12] = {9, 14, 9, 20, 9, 9, 11, 9, 9, 13, 9, 9};
    static const char *const s = "Raio 128: agora sim! (fjgy) 0123456789";
    fill(d, 0, 0, 1024, 768, 0x807050);
    for (LONG i = 0; i < 16; i++) /* solid, of odd sizes and places */
        fill(d, 5 + i * 33, 5 + (i & 3), 1 + i * 2, 40 - i, 0x0f1b2d * (ULONG)i + 0x40);
    for (ULONG i = 0; i < 6; i++) { /* hatches, over a colour and through */
        void *b = F(CreateHatchBrush)(i, 0xff0000 >> i);
        RECT r = {5 + (LONG)i * 53, 53, 50 + (LONG)i * 53, 95 + (LONG)i};
        F(SetBkMode)(d, i & 1 ? 1 : 2);
        F(SetBkColor)(d, 0xc0ffc0);
        F(SetBrushOrgEx)(d, (LONG)i * 3, (LONG)i, NULL);
        F(FillRect)(d, &r, b);
        F(DeleteObject)(b);
    }
    F(SetTextColor)(d, 0x2010e0);
    F(SetBkMode)(d, 2);
    for (LONG i = 0; i < 2; i++) { /* 1-bit patterns, 8 x 8 and 16 x 16 */
        void *m = F(CreateBitmap)(i ? 16 : 8, i ? 16 : 8, 1, 1, i ? big : weave), *b = F(CreatePatternBrush)(m), *o = F(SelectObject)(d, b);
        F(SetBrushOrgEx)(d, 3, 5, NULL);
        F(PatBlt)(d, 330 + i * 60, 53, 55, 41, PATCOPY);
        F(PatBlt)(d, 450 + i * 60, 53, 55, 41, PATINVERT);
        F(SelectObject)(d, o);
        F(DeleteObject)(b);
        F(DeleteObject)(m);
    }
    F(PatBlt)(d, 20, 20, 300, 12, DSTINVERT);
    static const UCHAR depth[6] = {1, 4, 8, 16, 24, 32};
    for (LONG i = 0; i < 6; i++) { /* pictures of each depth, 1:1 and stretched */
        dib(d, 5 + i * 67, 105, depth[i], 61, 47);
        dib(d, 420 + i * 95, 105, depth[i], 90, 33);
    }
    for (LONG i = 0; i < 4; i++) /* copies onto themselves, in each direction */
        F(BitBlt)(d, 5 + i * 120 + (i & 1 ? 9 : 0), 160 + (i & 2 ? 7 : 0), 100, 60, d, 5 + i * 120 + (i & 1 ? 0 : 9), 160 + (i & 2 ? 0 : 7), SRCCOPY);
    F(BitBlt)(d, 500, 160, 100, 60, d, 5, 100, SRCCOPY);
    F(BitBlt)(d, 504, 163, 100, 60, d, 500, 160, SRCCOPY);
    F(BitBlt)(d, 513, 160, 100, 60, d, 500, 163, SRCCOPY);
    F(BitBlt)(d, 500, 166, 100, 60, d, 507, 160, SRCCOPY);
    static const ULONG rops[8] = {SRCINVERT, SRCAND, SRCPAINT, NOTSRCCOPY, MERGEPAINT, PATPAINT, 0x00b8074a, 0x00e20746};
    for (LONG i = 0; i < 8; i++) { /* screen and memory sources with other operations */
        void *b = F(CreateSolidBrush)(0x30a050), *o = F(SelectObject)(d, b);
        F(BitBlt)(d, 630 + (i & 3) * 48, 160 + (i >> 2) * 32, 45, 30, d, 10, 105, rops[i]);
        F(BitBlt)(d, 830 + (i & 3) * 48, 160 + (i >> 2) * 32, 45, 30, memory, 3, 1, rops[i]);
        F(SelectObject)(d, o);
        F(DeleteObject)(b);
    }
    F(BitBlt)(memory, 0, 0, 200, 60, d, 5, 100, SRCCOPY); /* screen to memory and back */
    F(BitBlt)(d, 5, 235, 199, 60, memory, 0, 0, SRCCOPY);
    F(StretchBlt)(d, 210, 235, 150, 60, d, 5, 100, 200, 47, SRCCOPY);
    F(StretchBlt)(d, 459, 235, -90, 60, memory, 0, 0, 200, 60, SRCCOPY);
    static const char *const faces[5] = {"MS Sans Serif", "Courier New", "Times New Roman", "Arial", "Terminal"};
    for (LONG i = 0; i < 10; i++) { /* text */
        void *f = F(CreateFontA)(i < 5 ? 15 + i * 3 : 13 + i * 2, 0, 0, 0, i & 1 ? 700 : 400, i == 3, i == 2 || i == 7, i == 4, 0, 0, 0, 0, 0, faces[i % 5]);
        void *o = F(SelectObject)(d, f);
        F(SetTextColor)(d, 0xf0f0f0 - (ULONG)i * 0x181008);
        F(SetBkColor)(d, 0x301020 * (ULONG)(i & 3));
        F(SetBkMode)(d, i & 1 ? 1 : 2);
        text(d, 5 + (i / 5) * 420, 305 + (i % 5) * 32, s);
        F(SelectObject)(d, o);
        F(DeleteObject)(f);
    }
    RECT box = {470, 240, 600, 256};
    F(SetBkMode)(d, 2);
    F(ExtTextOutA)(d, 463, 238, 6, &box, s, length(s), NULL); /* opaque, clipped */
    F(ExtTextOutA)(d, 470, 262, 0, NULL, "Espacamento", 11, gaps);
    F(ExtTextOutA)(d, 470, 280, 4, &box, s, length(s), NULL); /* wholly clipped */
    text(d, -11, 470, "cortado na borda esquerda");
    text(d, 940, 470, "cortado na borda direita");
    void *turned = F(CreateFontA)(24, 0, 300, 300, 400, 0, 0, 0, 0, 0, 0, 0, 0, "Arial"), *old = F(SelectObject)(d, turned);
    F(SetBkMode)(d, 1);
    text(d, 620, 300, "Inclinado 30 graus");
    F(SelectObject)(d, F(CreateFontA)(90, 0, 0, 0, 700, 0, 0, 0, 0, 0, 0, 0, 0, "Arial"));
    F(SetTextColor)(d, 0x40c0ff);
    text(d, 5, 655, "Windows NT");
    F(SelectObject)(d, old);
    for (ULONG i = 0; i < 6; i++) { /* lines */
        void *n = F(CreatePen)(i < 5 ? i : 0, i == 5 ? 5 : 1, 0x00ffff - i * 0x1a), *o = F(SelectObject)(d, n);
        F(SetROP2)(d, i == 3 ? 7 : 13);
        F(MoveToEx)(d, 10, 500 + (LONG)i * 9, NULL);
        F(LineTo)(d, 150, 500 + (LONG)i * 9);
        F(MoveToEx)(d, 160 + (LONG)i * 9, 550, NULL);
        F(LineTo)(d, 160 + (LONG)i * 9, 499);
        F(MoveToEx)(d, 230, 500 + (LONG)i * 9, NULL);
        F(LineTo)(d, 330 - (LONG)i * 7, 550 - (LONG)i * 11);
        F(SelectObject)(d, o);
        F(DeleteObject)(n);
    }
    F(SetROP2)(d, 13);
    F(Ellipse)(d, 345, 495, 445, 555);
    void *region = F(CreateEllipticRgn)(460, 490, 760, 640), *hole = F(CreateRectRgn)(560, 530, 640, 580);
    F(CombineRgn)(region, region, hole, 4);
    F(SelectClipRgn)(d, region); /* everything again through a region of many rectangles */
    fill(d, 455, 485, 310, 160, 0x207020);
    dib(d, 470, 500, 8, 61, 47);
    dib(d, 660, 500, 32, 61, 47);
    F(BitBlt)(d, 520, 560, 200, 60, d, 5, 100, SRCCOPY);
    F(BitBlt)(d, 527, 564, 180, 50, d, 520, 560, SRCCOPY);
    F(SetTextColor)(d, 0xffffff);
    text(d, 480, 550, "Texto atraves de uma regiao com um buraco no meio");
    F(PatBlt)(d, 600, 485, 40, 160, DSTINVERT);
    F(SelectClipRgn)(d, NULL);
    for (LONG i = 0; i < 6; i++) /* off the edges */
        fill(d, i & 1 ? 1010 : -10, 560 + i * 12, 25, 8, 0xff8000);
    F(BitBlt)(d, -20, 640, 60, 10, d, 100, 105, SRCCOPY);
    F(BitBlt)(d, 1000, 640, 60, 10, d, 100, 105, SRCCOPY);
    dib(d, 990, 590, 24, 61, 47);
    F(GdiFlush)();
}

static char report[1024];
static ULONG used;
static void say(const char *s) {
    while (*s && used < sizeof report)
        report[used++] = *s++;
}
static void number(ULONG v) {
    char b[12], *p = b + 11;
    *p = 0;
    do
        *--p = (char)('0' + v % 10);
    while (v /= 10);
    say(p);
}
static void measure(void *d, void *memory, ULONG kind, const char *name) {
    static const char line[] = "The quick brown fox jumps over the lazy dog 0123456789 abcdefghijklmnopqrst";
    ULONG start = F(GetTickCount)(), n = 0, t;
    do {
        for (ULONG k = 0; k < 4; k++, n++) {
            LONG at = (LONG)(n * 7 % 97);
            if (kind == 0)
                fill(d, 100 + at, 100, 500, 400, n * 0x30507);
            else if (kind == 1)
                F(BitBlt)(d, 100, 100, 600, 400, d, 100, 112, SRCCOPY);
            else if (kind == 2)
                text(d, 100 + at, 100 + at * 4, line);
            else if (kind == 3)
                F(BitBlt)(d, 100 + at, 100, 200, 200, memory, 0, 0, SRCCOPY);
            else if (kind == 4)
                fill(d, 100 + at, 100 + at, 16, 16, n * 0x30507);
            else
                F(PatBlt)(d, 100 + at, 100, 300, 300, PATINVERT);
        }
        F(GdiFlush)();
    } while ((t = F(GetTickCount)() - start) < 3000);
    say(name);
    say(": ");
    number(n * 1000 / t);
    say(" a second\r\n");
}

void DriverEntry(void) {
    void *instance = F(GetModuleHandleA)(NULL), *file;
    WNDCLASS c = {.proc = procedure, .instance = instance, .name = "drawtest"};
    ULONG n;
    MSG m;
    F(RegisterClassA)(&c);
    F(ShowCursor)(0);
    void *w = F(CreateWindowExA)(8, "drawtest", "drawtest", 0x90000000, 0, 0, 1024, 768, NULL, NULL, instance, NULL);
    F(UpdateWindow)(w);
    void *d = F(GetDC)(w), *memory = F(CreateCompatibleDC)(d);
    F(SelectObject)(memory, F(CreateCompatibleBitmap)(d, 200, 200));
    fill(memory, 0, 0, 200, 200, 0x6080c0);
    for (LONG i = 0; i < 20; i++)
        fill(memory, i * 10, i * 7 % 60, 9, 50, 0x0c1811 * (ULONG)i);
    measure(d, memory, 0, "fill 500x400");
    measure(d, memory, 1, "scroll 600x400");
    measure(d, memory, 2, "text, 75 letters");
    measure(d, memory, 3, "picture 200x200");
    measure(d, memory, 4, "fill 16x16");
    measure(d, memory, 5, "invert by brush 300x300");
    file = F(CreateFileA)("c:\\draw.txt", 0x40000000, 0, NULL, 2, 0x80, NULL);
    F(WriteFile)(file, report, used, &n, NULL);
    F(CloseHandle)(file);
    scene(d, memory);
    while (F(GetMessageA)(&m, NULL, 0, 0))
        F(DispatchMessageA)(&m);
    F(ExitProcess)(0);
}
