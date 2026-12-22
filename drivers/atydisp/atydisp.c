/* Display driver for the ATI Rage 128 and Radeon 2D engine (Windows NT 4.0, 32 bits a pixel). ../atymini maps the card.
 *
 * The screen is a device surface: GDI never touches its memory. A PowerPC in little-endian mode reaches the 32-bit word
 * at address A ^ 4, so a plain frame buffer shows each pair of pixels exchanged. The engine does the fills, patterns,
 * copies, text and 1-bit pictures; the rest goes through a copy of the screen in memory, by rectangles: read, let GDI
 * draw, write back. */
#include "winddi.h"
#include "aty.h"

enum { TAG = 0x44595441, TEXT_WORDS = 8192 };
enum { /* DP_GUI_MASTER_CNTL: own pitches and offsets, 32 bits, no colour compare, auxiliary clip or write mask */
    GMC = 1 | 2 | 6 << 8 | 7 << 28,
    GMC_CLIP = 1 << 3,
    BRUSH_COLOUR_8X8 = 10 << 4,
    BRUSH_SOLID = 13 << 4,
    BRUSH_NONE = 15 << 4,
    SOURCE_MONO_OPAQUE = 0,
    SOURCE_MONO = 1 << 12,
    SOURCE_COLOUR = 3 << 12,
    FROM_MEMORY = 2 << 24,
    FROM_HOST = 3 << 24,
};
typedef struct {
    ATY_INFO a;
    void *driver, *hdev, *hsurf, *hshadow, *hpal;
    SURFOBJ *shadow;
    ULONG *bits;         /* the shadow's pixels, a.width a row */
    ULONG *text;         /* 1-bit rows on their way to the engine */
    ULONG pitch_offset;
    BOOLEAN busy;        /* the engine may still draw */
    BOOLEAN dead;        /* it stopped answering: everything by software */
    BOOLEAN cursor;      /* the card's cursor has a shape */
    LONG hot_x, hot_y;
} PDEV;
typedef void RECTANGLE(PDEV *, const RECTL *, void *);

static inline ULONG rd(PDEV *p, ULONG r) {
    return device_read32(p->a.registers, r);
}
static inline void wr(PDEV *p, ULONG r, ULONG v) {
    device_write32(p->a.registers, r, v);
}

/* ---- The engine ---- */
static BOOLEAN room(PDEV *p, ULONG n) { /* n free entries in the command queue */
    ULONG reg = p->a.rage128 ? R128_GUI_STAT : RADEON_RBBM_STATUS, mask = p->a.rage128 ? 0xfff : 0x7f;
    for (ULONG i = 0; i < 2000000 && !p->dead; i++)
        if ((rd(p, reg) & mask) >= n)
            return TRUE;
    p->dead = TRUE;
    return FALSE;
}
static void idle(PDEV *p) { /* before the processor touches video memory */
    __asm__ volatile("eieio" ::: "memory");
    if (!p->busy || !room(p, 64))
        return;
    ULONG status = p->a.rage128 ? R128_GUI_STAT : RADEON_RBBM_STATUS;
    ULONG cache = p->a.rage128 ? R128_PC_NGUI_CTLSTAT : RADEON_DSTCACHE_CTLSTAT, i;
    for (i = 0; i < 2000000 && rd(p, status) >> 31; i++)
        ;
    if (i < 2000000) {
        wr(p, cache, rd(p, cache) | (p->a.rage128 ? 0xff : 0xf));
        for (i = 0; i < 2000000 && rd(p, cache) >> 31; i++)
            ;
    }
    p->dead = i == 2000000;
    p->busy = FALSE;
}
static void engine_start(PDEV *p) {
    p->dead = FALSE;
    p->busy = TRUE;
    idle(p);
    if (!room(p, 16))
        return;
    if (p->a.rage128) {
        p->pitch_offset = p->a.stride / 32 << 21 | p->a.screen_offset >> 5; /* pitch in 8 pixels */
        wr(p, R128_SCALE_3D_CNTL, 0);
        wr(p, R128_PM4_BUFFER_CNTL, 0); /* commands from the registers */
        wr(p, R128_DP_DATATYPE, 0);     /* host data little-endian */
        wr(p, R128_AUX_SC_CNTL, 0);
    } else {
        p->pitch_offset = p->a.stride / 64 << 22 | (p->a.engine_base + p->a.screen_offset) >> 10;
        wr(p, RADEON_RBBM_GUICNTL, 0); /* host data little-endian */
    }
    wr(p, DEFAULT_SC_BOTTOM_RIGHT, 0x1fff1fff);
    wr(p, DST_PITCH_OFFSET, p->pitch_offset);
    wr(p, SRC_PITCH_OFFSET, p->pitch_offset);
    wr(p, CLR_CMP_CNTL, 0);
    wr(p, DP_WRITE_MASK, ~0u);
    p->busy = TRUE;
}
static void rectangle(PDEV *p, LONG x, LONG y, LONG w, LONG h) {
    wr(p, DST_Y_X, (ULONG)y << 16 | (ULONG)x);
    wr(p, DST_HEIGHT_WIDTH, (ULONG)h << 16 | (ULONG)w);
    p->busy = TRUE;
}
typedef struct {
    ULONG rop, colour;
    const ULONG *pattern;
    LONG x, y; /* the pattern's origin */
} FILL;
static void fill(PDEV *p, const RECTL *r, void *context) {
    const FILL *f = context;
    if (!room(p, 6))
        return;
    wr(p, DP_GUI_MASTER_CNTL, GMC | (f->pattern ? BRUSH_COLOUR_8X8 : BRUSH_SOLID) | SOURCE_COLOUR | f->rop << 16 | FROM_MEMORY);
    wr(p, DP_CNTL, 3);
    if (f->pattern) {
        wr(p, BRUSH_Y_X, (ULONG)(-f->y & 7) << 8 | (ULONG)(-f->x & 7));
        for (ULONG i = 0; i < 64; i++) {
            if (!(i & 15) && !room(p, 16))
                return;
            wr(p, BRUSH_DATA0 + 4 * i, f->pattern[i]);
        }
        if (!room(p, 2))
            return;
    } else
        wr(p, DP_BRUSH_FRGD_CLR, f->colour);
    rectangle(p, r->left, r->top, r->right - r->left, r->bottom - r->top);
}
typedef struct {
    ULONG rop;
    LONG dx, dy; /* from the destination to the source */
} MOVE;
static void move(PDEV *p, const RECTL *r, void *context) {
    const MOVE *m = context;
    LONG w = r->right - r->left, h = r->bottom - r->top;
    LONG right = m->dx < 0 ? w - 1 : 0, down = m->dy < 0 ? h - 1 : 0; /* begin where the source is not yet overwritten */
    if (!room(p, 5))
        return;
    wr(p, DP_GUI_MASTER_CNTL, GMC | BRUSH_NONE | SOURCE_COLOUR | m->rop << 16 | FROM_MEMORY);
    wr(p, DP_CNTL, (right ? 0 : 1) | (down ? 0 : 2));
    wr(p, SRC_Y_X, (ULONG)(r->top + m->dy + down) << 16 | (ULONG)(r->left + m->dx + right));
    rectangle(p, r->left + right, r->top + down, w, h);
}
/* 1-bit rows (the leftmost pixel in bit 7 of the first byte) in two colours, or one over what is there. */
typedef struct {
    const ULONG *bits;
    LONG x, y, words; /* the first pixel's place, 32-pixel words a row */
    ULONG fore, back;
    BOOLEAN opaque;
} MONO;
static void mono(PDEV *p, const RECTL *r, void *context) {
    const MONO *m = context;
    ULONG n = (ULONG)(r->bottom - r->top) * (ULONG)m->words, last = p->a.rage128 ? 1 : 0;
    const ULONG *w = m->bits + (r->top - m->y) * m->words;
    if (!room(p, 8))
        return;
    wr(p, DP_GUI_MASTER_CNTL, GMC | GMC_CLIP | BRUSH_NONE | (m->opaque ? SOURCE_MONO_OPAQUE : SOURCE_MONO) | 0xcc << 16 | FROM_HOST);
    wr(p, DP_CNTL, 3);
    wr(p, DP_SRC_FRGD_CLR, m->fore);
    wr(p, DP_SRC_BKGD_CLR, m->back);
    wr(p, SC_TOP_LEFT, (ULONG)r->top << 16 | (ULONG)r->left);
    wr(p, SC_BOTTOM_RIGHT, ((ULONG)r->bottom - last) << 16 | ((ULONG)r->right - last)); /* the Rage's is inclusive */
    rectangle(p, m->x, r->top, m->words * 32, r->bottom - r->top);
    for (ULONG i = 0; i < n; i++) {
        if (!(i & 7) && !room(p, 8))
            return;
        wr(p, i + 1 == n ? HOST_DATA_LAST : HOST_DATA0 + 4 * (i & 7), w[i]);
    }
}

/* ---- Rectangles ---- */
static BOOLEAN intersect(RECTL *r, const RECTL *b) {
    if (r->left < b->left)
        r->left = b->left;
    if (r->top < b->top)
        r->top = b->top;
    if (r->right > b->right)
        r->right = b->right;
    if (r->bottom > b->bottom)
        r->bottom = b->bottom;
    return r->left < r->right && r->top < r->bottom;
}
static void unite(RECTL *r, const RECTL *b) {
    if (b->left >= b->right || b->top >= b->bottom)
        return;
    if (r->left >= r->right) {
        *r = *b;
        return;
    }
    r->left = b->left < r->left ? b->left : r->left;
    r->top = b->top < r->top ? b->top : r->top;
    r->right = b->right > r->right ? b->right : r->right;
    r->bottom = b->bottom > r->bottom ? b->bottom : r->bottom;
}
static BOOLEAN visible(PDEV *p, CLIPOBJ *clip, RECTL *r) { /* cut to the screen and the clip's bounds */
    RECTL screen = {0, 0, (LONG)p->a.width, (LONG)p->a.height};
    return intersect(r, &screen) && (!clip || clip->iDComplexity == DC_TRIVIAL || intersect(r, &clip->rclBounds));
}
static void clipped(PDEV *p, CLIPOBJ *clip, RECTL r, ULONG order, RECTANGLE *draw, void *context) {
    if (!visible(p, clip, &r))
        return;
    if (!clip || clip->iDComplexity != DC_COMPLEX) {
        draw(p, &r, context);
        return;
    }
    ENUMRECTS e;
    ULONG more;
    CLIPOBJ_cEnumStart(clip, FALSE, 0, order, 0);
    do {
        more = CLIPOBJ_bEnum(clip, sizeof e, &e) & 0xff;
        for (ULONG i = 0; i < e.c && i < 16; i++) {
            RECTL part = e.r[i];
            if (intersect(&part, &r))
                draw(p, &part, context);
        }
    } while (more);
}

/* ---- The shadow: the screen's pixels between rectangles are not kept there ---- */
static void get(PDEV *p, const RECTL *r, void *context) {
    idle(p);
    for (LONG y = r->top; y < r->bottom; y++) {
        const volatile ULONG *s = (ULONG *)((char *)p->a.screen + (ULONG)y * p->a.stride);
        ULONG *d = p->bits + (ULONG)y * p->a.width;
        for (LONG x = r->left; x < r->right; x++)
            d[x] = s[x ^ 1];
    }
}
static void put_row(PDEV *p, LONG y, LONG left, LONG right, const ULONG *s) { /* s: the pixel at x 0 */
    volatile ULONG *d = (ULONG *)((char *)p->a.screen + (ULONG)y * p->a.stride);
    LONG x = left;
    if (x & 1 && x < right)
        d[x ^ 1] = s[x], x++;
    for (; x + 1 < right; x += 2) {
        d[x + 1] = s[x];
        d[x] = s[x + 1];
    }
    if (x < right)
        d[x ^ 1] = s[x];
}
static void put(PDEV *p, const RECTL *r, void *context) {
    idle(p);
    for (LONG y = r->top; y < r->bottom; y++)
        put_row(p, y, r->left, r->right, p->bits + (ULONG)y * p->a.width);
}
typedef struct {
    const SURFOBJ *source;
    const ULONG *table; /* NULL: the pixels are the screen's */
    LONG dx, dy;
} PICTURE;
static void picture(PDEV *p, const RECTL *r, void *context) {
    const PICTURE *q = context;
    ULONG row[64];
    idle(p);
    for (LONG y = r->top; y < r->bottom; y++) {
        const UCHAR *s = (UCHAR *)q->source->pvScan0 + (y + q->dy) * q->source->lDelta;
        if (!q->table) {
            put_row(p, y, r->left, r->right, (ULONG *)s + q->dx);
            continue;
        }
        for (LONG x = r->left; x < r->right; x += 64) {
            LONG n = r->right - x < 64 ? r->right - x : 64;
            for (LONG i = 0; i < n; i++) {
                LONG at = x + i + q->dx;
                row[i] = q->table[q->source->iBitmapFormat == BMF_8BPP ? s[at] : s[at >> 1] >> (at & 1 ? 0 : 4) & 15];
            }
            put_row(p, y, x, x + n, row - x);
        }
    }
}

/* ---- Drawing ---- */
static BOOLEAN is_screen(const SURFOBJ *s) {
    return s && s->iType == STYPE_DEVICE;
}
static PDEV *owner(const SURFOBJ *a, const SURFOBJ *b) {
    return (PDEV *)(is_screen(a) ? a : b)->dhpdev;
}
/* A picture in memory onto the screen, SRCCOPY. FALSE: not by this way. */
static BOOLEAN upload(PDEV *p, SURFOBJ *source, CLIPOBJ *clip, XLATEOBJ *colours, const RECTL *to, const POINTL *from) {
    if (source->iType != STYPE_BITMAP || !source->pvScan0)
        return FALSE;
    PICTURE q = {source, NULL, from->x - to->left, from->y - to->top};
    ULONG format = source->iBitmapFormat;
    BOOLEAN same = !colours || colours->flXlate & XO_TRIVIAL, table = !same && colours->flXlate & XO_TABLE && colours->pulXlate;
    if (format == BMF_32BPP && same) {
        clipped(p, clip, *to, CD_ANY, picture, &q);
        return TRUE;
    }
    if (((format == BMF_8BPP && colours && colours->cEntries >= 256) || (format == BMF_4BPP && colours && colours->cEntries >= 16)) &&
        table) {
        q.table = colours->pulXlate;
        clipped(p, clip, *to, CD_ANY, picture, &q);
        return TRUE;
    }
    if (format != BMF_1BPP || !table || colours->cEntries < 2 || p->dead)
        return FALSE;
    /* Whole 32-pixel words from the one that holds the first pixel; the scissor hides what is left of it. */
    RECTL r = *to;
    if (!visible(p, clip, &r))
        return TRUE;
    LONG first = (r.left + q.dx) & ~31, x = first - q.dx, words = (r.right - x + 31) >> 5;
    LONG have = (source->cx + 31) >> 5, rows = TEXT_WORDS / words;
    if (x < 0) /* a negative corner: let GDI expand it */
        return FALSE;
    for (LONG y = r.top; y < r.bottom; y += rows) {
        RECTL band = {r.left, y, r.right, y + rows < r.bottom ? y + rows : r.bottom};
        ULONG *w = p->text;
        for (LONG j = band.top; j < band.bottom; j++) {
            const ULONG *s = (ULONG *)((char *)source->pvScan0 + (j + q.dy) * source->lDelta);
            for (LONG i = 0; i < words; i++)
                *w++ = first / 32 + i < have ? s[first / 32 + i] : 0;
        }
        MONO m = {p->text, x, y, words, colours->pulXlate[1], colours->pulXlate[0], TRUE};
        clipped(p, clip, band, CD_ANY, mono, &m);
    }
    return TRUE;
}

ULONG DrvBitBlt(SURFOBJ *target, SURFOBJ *source, SURFOBJ *mask, CLIPOBJ *clip, XLATEOBJ *colours, RECTL *to, POINTL *from,
                POINTL *mask_at, BRUSHOBJ *brush, POINTL *brush_at, ULONG rop4) {
    PDEV *p = owner(target, source);
    ULONG rop = rop4 & 0xff;
    BOOLEAN one = (rop4 >> 8 & 0xff) == rop, use_source = ((rop >> 2 ^ rop) & 0x33) != 0, use_brush = ((rop >> 4 ^ rop) & 15) != 0;
    SURFOBJ *in = is_screen(source) ? p->shadow : source, *out = is_screen(target) ? p->shadow : target;
    if (!is_screen(target)) { /* from the screen into memory */
        RECTL r = {from->x, from->y, from->x + to->right - to->left, from->y + to->bottom - to->top};
        if (visible(p, NULL, &r))
            get(p, &r, NULL);
        return EngBitBlt(target, in, mask, clip, colours, to, from, mask_at, brush, brush_at, rop4);
    }
    RECTL r = *to;
    if (!visible(p, clip, &r))
        return TRUE;
    if (one && !use_source && !p->dead) {
        FILL f = {.rop = rop};
        if (use_brush) {
            f.colour = brush->iSolidColor;
            if (f.colour == ~0u) {
                f.pattern = brush->pvRbrush ? brush->pvRbrush : BRUSHOBJ_pvGetRbrush(brush);
                f.x = brush_at->x;
                f.y = brush_at->y;
            }
        }
        if (!use_brush || f.colour != ~0u || f.pattern) {
            clipped(p, clip, *to, CD_ANY, fill, &f);
            return TRUE;
        }
    }
    if (one && use_source && !use_brush && is_screen(source) && !p->dead) {
        MOVE m = {rop, from->x - to->left, from->y - to->top};
        if (r.left + m.dx >= 0 && r.top + m.dy >= 0 && r.right + m.dx <= (LONG)p->a.width && r.bottom + m.dy <= (LONG)p->a.height) {
            clipped(p, clip, *to, m.dy < 0 ? m.dx < 0 ? CD_LEFTUP : CD_RIGHTUP : m.dx < 0 ? CD_LEFTDOWN : CD_RIGHTDOWN, move, &m);
            return TRUE;
        }
    }
    if (one && rop == 0xcc && !is_screen(source)) {
        if (upload(p, source, clip, colours, to, from))
            return TRUE;
        /* Another format: GDI converts it in the shadow, which needs nothing from the screen. */
        POINTL at = {from->x + r.left - to->left, from->y + r.top - to->top};
        if (!EngCopyBits(p->shadow, source, NULL, colours, &r, &at))
            return FALSE;
        clipped(p, clip, r, CD_ANY, put, NULL);
        return TRUE;
    }
    get(p, &r, NULL);
    if (is_screen(source)) {
        RECTL s = {from->x, from->y, from->x + to->right - to->left, from->y + to->bottom - to->top};
        if (visible(p, NULL, &s))
            get(p, &s, NULL);
    }
    ULONG done = EngBitBlt(out, in, mask, clip, colours, to, from, mask_at, brush, brush_at, rop4);
    put(p, &r, NULL);
    return done;
}
ULONG DrvCopyBits(SURFOBJ *target, SURFOBJ *source, CLIPOBJ *clip, XLATEOBJ *colours, RECTL *to, POINTL *from) {
    return DrvBitBlt(target, source, NULL, clip, colours, to, from, NULL, NULL, NULL, 0xcccc);
}

/* Patterns of 8 x 8, whatever their colours; others stay with GDI. */
ULONG DrvRealizeBrush(BRUSHOBJ *brush, SURFOBJ *target, SURFOBJ *pattern, SURFOBJ *mask, XLATEOBJ *colours, ULONG hatch) {
    if (!pattern || mask || pattern->cx != 8 || pattern->cy != 8 || pattern->iType != STYPE_BITMAP || !pattern->pvScan0)
        return FALSE;
    ULONG *out = BRUSHOBJ_pvAllocRbrush(brush, 64 * 4);
    if (!out)
        return FALSE;
    for (LONG y = 0; y < 8; y++) {
        const UCHAR *s = (UCHAR *)pattern->pvScan0 + y * pattern->lDelta;
        for (LONG x = 0; x < 8; x++) {
            ULONG c;
            switch (pattern->iBitmapFormat) {
            case BMF_1BPP:
                c = s[0] >> (7 - x) & 1;
                break;
            case BMF_4BPP:
                c = s[x >> 1] >> (x & 1 ? 0 : 4) & 15;
                break;
            case BMF_8BPP:
                c = s[x];
                break;
            case BMF_16BPP:
                c = ((USHORT *)s)[x];
                break;
            case BMF_24BPP:
                c = s[3 * x] | (ULONG)s[3 * x + 1] << 8 | (ULONG)s[3 * x + 2] << 16;
                break;
            case BMF_32BPP:
                c = ((ULONG *)s)[x];
                break;
            default:
                return FALSE;
            }
            *out++ = colours && !(colours->flXlate & XO_TRIVIAL) ? XLATEOBJ_iXlate(colours, c) : c;
        }
    }
    return TRUE;
}

/* A glyph's bits into the rows at p->text, whose corner is x, y on the screen. */
static void glyph(PDEV *p, const GLYPHPOS *g, LONG gx, LONG gy, LONG x, LONG y, LONG words, LONG rows) {
    const GLYPHBITS *b = g->pgdf ? *g->pgdf : NULL;
    if (!b)
        return;
    LONG left = gx + b->ptlOrigin.x - x, top = gy + b->ptlOrigin.y - y, pitch = (b->cx + 7) >> 3, bytes = words * 4;
    const UCHAR *s = b->aj;
    for (LONG j = 0; j < b->cy; j++, s += pitch) {
        if (top + j < 0 || top + j >= rows)
            continue;
        UCHAR *d = (UCHAR *)(p->text + (top + j) * words);
        LONG at = left >> 3, shift = left & 7;
        for (LONG i = 0; i < pitch; i++, at++) {
            if (at >= 0 && at < bytes)
                d[at] |= s[i] >> shift;
            if (shift && at + 1 >= 0 && at + 1 < bytes)
                d[at + 1] |= (UCHAR)(s[i] << (8 - shift));
        }
    }
}
ULONG DrvTextOut(SURFOBJ *target, STROBJ *string, FONTOBJ *font, CLIPOBJ *clip, RECTL *extra, RECTL *opaque, BRUSHOBJ *fore,
                 BRUSHOBJ *back, POINTL *origin, ULONG mix) {
    PDEV *p = (PDEV *)target->dhpdev;
    RECTL box = string->rclBkGround;
    BOOLEAN any = visible(p, clip, &box);
    LONG x = box.left & ~31, words = (box.right - x + 31) >> 5, rows = box.bottom - box.top;
    if (p->dead || font->flFontType & FO_GRAY16 || (mix & 0xffff) != 0x0d0d || fore->iSolidColor == ~0u ||
        (opaque && back->iSolidColor == ~0u) || (any && words * rows > TEXT_WORDS)) {
        RECTL all = string->rclBkGround;
        if (opaque)
            unite(&all, opaque);
        for (RECTL *e = extra; e && e->left < e->right; e++)
            unite(&all, e);
        if (!visible(p, clip, &all))
            return TRUE;
        get(p, &all, NULL);
        ULONG done = EngTextOut(p->shadow, string, font, clip, extra, opaque, fore, back, origin, mix);
        put(p, &all, NULL);
        return done;
    }
    FILL f = {.rop = 0xf0};
    if (opaque) {
        f.colour = back->iSolidColor;
        clipped(p, clip, *opaque, CD_ANY, fill, &f);
    }
    if (any) {
        GLYPHPOS *g = string->pgp;
        ULONG n = string->cGlyphs, more = FALSE;
        for (LONG i = 0; i < words * rows; i++)
            p->text[i] = 0;
        if (!g)
            STROBJ_vEnumStart(string);
        do {
            if (!string->pgp)
                more = STROBJ_bEnum(string, &n, &g) & 0xff;
            for (ULONG i = 0; i < n; i++) /* a fixed pitch: only the first position is given */
                if (string->ulCharInc)
                    glyph(p, g + i, g->ptl.x + (LONG)(i * string->ulCharInc), g->ptl.y, x, box.top, words, rows);
                else
                    glyph(p, g + i, g[i].ptl.x, g[i].ptl.y, x, box.top, words, rows);
        } while (more);
        MONO m = {p->text, x, box.top, words, fore->iSolidColor, 0, FALSE};
        clipped(p, clip, box, CD_ANY, mono, &m);
    }
    f.colour = fore->iSolidColor;
    for (RECTL *e = extra; e && e->left < e->right; e++) /* underlines */
        clipped(p, clip, *e, CD_ANY, fill, &f);
    return TRUE;
}

ULONG DrvStrokePath(SURFOBJ *target, void *path, CLIPOBJ *clip, void *xform, BRUSHOBJ *brush, POINTL *brush_at, void *attributes,
                    ULONG mix) {
    PDEV *p = (PDEV *)target->dhpdev;
    RECTL r;
    PATHOBJ_vGetBounds(path, &r);
    r = (RECTL){(r.left >> 4) - 1, (r.top >> 4) - 1, (r.right >> 4) + 2, (r.bottom >> 4) + 2};
    if (!visible(p, clip, &r))
        return TRUE;
    get(p, &r, NULL);
    ULONG done = EngStrokePath(p->shadow, path, clip, xform, brush, brush_at, attributes, mix);
    put(p, &r, NULL);
    return done;
}
ULONG DrvLineTo(SURFOBJ *target, CLIPOBJ *clip, BRUSHOBJ *brush, LONG x1, LONG y1, LONG x2, LONG y2, RECTL *bounds, ULONG mix) {
    PDEV *p = (PDEV *)target->dhpdev;
    LONG left = x1 < x2 ? x1 : x2, right = x1 < x2 ? x2 : x1, top = y1 < y2 ? y1 : y2, bottom = y1 < y2 ? y2 : y1;
    RECTL r = {left, top, right + 1, bottom + 1};
    if ((x1 == x2 || y1 == y2) && (mix & 0xff) == 0x0d && brush->iSolidColor != ~0u && !p->dead) {
        if (x1 == x2 && y1 == y2)
            return TRUE;
        FILL f = {.rop = 0xf0, .colour = brush->iSolidColor}; /* without the last point */
        r.left += x2 < x1;
        r.right -= x2 > x1;
        r.top += y2 < y1;
        r.bottom -= y2 > y1;
        clipped(p, clip, r, CD_ANY, fill, &f);
        return TRUE;
    }
    if (!visible(p, clip, &r))
        return TRUE;
    get(p, &r, NULL);
    ULONG done = EngLineTo(p->shadow, clip, brush, x1, y1, x2, y2, bounds, mix);
    put(p, &r, NULL);
    return done;
}

/* ---- The cursor: 64 x 64, for each row 64 AND bits and 64 XOR bits; that is how Windows makes its own ---- */
static void cursor_show(PDEV *p, BOOLEAN on) {
    ULONG v = rd(p, CRTC_GEN_CNTL);
    if ((v & CRTC_CUR_EN) != (on ? CRTC_CUR_EN : 0u))
        wr(p, CRTC_GEN_CNTL, v ^ CRTC_CUR_EN);
}
void DrvMovePointer(SURFOBJ *target, LONG x, LONG y, RECTL *bounds) {
    PDEV *p = (PDEV *)target->dhpdev;
    if (x == -1 || !p->cursor) {
        cursor_show(p, FALSE);
        return;
    }
    x -= p->hot_x;
    y -= p->hot_y;
    ULONG cut_x = x < 0 ? -x : 0, cut_y = y < 0 ? -y : 0;
    if (cut_x > 63 || cut_y > 63) {
        cursor_show(p, FALSE);
        return;
    }
    wr(p, CUR_HORZ_VERT_OFF, 1u << 31 | cut_x << 16 | cut_y); /* bit 31: until CUR_OFFSET, all three at once */
    wr(p, CUR_HORZ_VERT_POSN, 1u << 31 | (cut_x ? 0 : (ULONG)x) << 16 | (cut_y ? 0 : (ULONG)y));
    wr(p, CUR_OFFSET, p->a.cursor_offset + cut_y * 16);
    cursor_show(p, TRUE);
}
ULONG DrvSetPointerShape(SURFOBJ *target, SURFOBJ *mask, SURFOBJ *colour, XLATEOBJ *colours, LONG hot_x, LONG hot_y, LONG x, LONG y,
                         RECTL *bounds, ULONG flags) {
    PDEV *p = (PDEV *)target->dhpdev;
    cursor_show(p, FALSE);
    p->cursor = FALSE;
    if (!mask)
        return SPS_ACCEPT_NOEXCLUDE; /* no cursor */
    LONG h = mask->cy / 2, bytes = (mask->cx + 7) >> 3;
    if (colour || mask->cx > 64 || h > 64 || !mask->pvScan0)
        return SPS_DECLINE; /* GDI draws it */
    volatile ULONG *d = (ULONG *)((char *)p->a.screen + p->a.cursor_offset - p->a.screen_offset);
    for (LONG y = 0; y < 64; y++) {
        union {
            UCHAR b[16];
            ULONG w[4];
        } row = {.w = {~0u, ~0u, 0, 0}};
        for (LONG i = 0; y < h && i < bytes; i++) {
            row.b[i] = ((UCHAR *)mask->pvScan0)[y * mask->lDelta + i];
            row.b[8 + i] = ((UCHAR *)mask->pvScan0)[(y + h) * mask->lDelta + i];
        }
        for (LONG i = 0; i < 4; i++)
            d[(y * 4 + i) ^ 1] = row.w[i];
    }
    __asm__ volatile("eieio" ::: "memory");
    wr(p, CUR_CLR0, 0);
    wr(p, CUR_CLR1, 0xffffff);
    p->cursor = TRUE;
    p->hot_x = hot_x;
    p->hot_y = hot_y;
    DrvMovePointer(target, x, y, NULL);
    return SPS_ACCEPT_NOEXCLUDE;
}

/* ---- The device ---- */
static BOOLEAN card(void *driver, ATY_INFO *a) {
    ULONG n;
    a->size = 0;
    return !EngDeviceIoControl(driver, IOCTL_ATY_INFO, NULL, 0, a, sizeof *a, &n) && a->size == sizeof *a;
}
ULONG DrvGetModes(void *driver, ULONG size, DEVMODEW *out) {
    static const WCHAR name[] = L"atydisp";
    ATY_INFO a;
    if (!card(driver, &a))
        return 0;
    if (!out)
        return sizeof *out;
    if (size < sizeof *out)
        return 0;
    memset(out, 0, sizeof *out);
    memcpy(out->dmDeviceName, name, sizeof name);
    out->dmSpecVersion = out->dmDriverVersion = 0x401;
    out->dmSize = sizeof *out;
    out->dmFields = 0x7c0000; /* depth, width, height, flags, frequency */
    out->dmBitsPerPel = 32;
    out->dmPelsWidth = a.width;
    out->dmPelsHeight = a.height;
    out->dmDisplayFrequency = 60;
    return sizeof *out;
}
static void copy(void *to, const void *from, ULONG room_for, ULONG size) {
    memcpy(to, from, room_for < size ? room_for : size);
}
/* There is one mode, the firmware's, whatever the caller asks for. */
void *DrvEnablePDEV(DEVMODEW *mode, WCHAR *address, ULONG patterns, void **hatches, ULONG caps_size, void *caps, ULONG info_size,
                    void *info, void *hdev, WCHAR *name, void *driver) {
    static const LOGFONTW fonts[3] = {
            {.lfHeight = 16, .lfWidth = 7, .lfWeight = 700, .lfPitchAndFamily = 2, .lfFaceName = L"System"},
            {.lfHeight = 12, .lfWidth = 9, .lfWeight = 400, .lfClipPrecision = 2, .lfQuality = 2, .lfPitchAndFamily = 2,
             .lfFaceName = L"MS Sans Serif"},
            {.lfHeight = 12, .lfWidth = 9, .lfWeight = 400, .lfClipPrecision = 2, .lfQuality = 2, .lfPitchAndFamily = 1,
             .lfFaceName = L"Courier"}};
    /* sRGB-like phosphors, as NT's own frame buffer driver gives when the miniport does not know them */
    static const LONG colours[30] = {6700, 3300, 0, 2100, 7100, 0, 1400, 800, 0, [18] = 3127, 3290, 0, 20000, 20000, 20000};
    PDEV *p = EngAllocMem(1, sizeof *p, TAG);
    if (!p)
        return NULL;
    p->driver = driver;
    if (!card(driver, &p->a) || !(p->hpal = EngCreatePalette(2, 0, NULL, 0xff0000, 0xff00, 0xff))) {
        EngFreeMem(p);
        return NULL;
    }
    GDIINFO g;
    memset(&g, 0, sizeof g);
    g.ulVersion = 0x4000;
    g.ulTechnology = 1; /* a raster display */
    g.ulHorzSize = 320;
    g.ulVertSize = 240;
    g.ulHorzRes = g.ulPanningHorzRes = p->a.width;
    g.ulVertRes = g.ulPanningVertRes = p->a.height;
    g.cBitsPixel = 32;
    g.cPlanes = 1;
    g.ulNumColors = ~0u;
    g.ulLogPixelsX = g.ulLogPixelsY = mode && mode->dmLogPixels ? mode->dmLogPixels : 96;
    g.flTextCaps = 0x2000;
    g.ulDACRed = g.ulDACGreen = g.ulDACBlue = 8;
    g.ulAspectX = g.ulAspectY = 36;
    g.ulAspectXY = 51;
    g.xStyleStep = g.yStyleStep = 1;
    g.denStyleStep = 3;
    memcpy(g.ciDevice, colours, sizeof g.ciDevice);
    g.ulPrimaryOrder = 4;
    g.ulHTPatternSize = 3;
    g.ulHTOutputFormat = 7; /* 32 bits */
    g.flHTFlags = 4;
    g.ulVRefresh = 60;
    g.ulBltAlignment = 1;
    copy(caps, &g, caps_size, sizeof g);
    DEVINFO d;
    memset(&d, 0, sizeof d);
    d.flGraphicsCaps = 0x500; /* opaque rectangles with text, monochrome dither */
    d.lfDefaultFont = fonts[0];
    d.lfAnsiVarFont = fonts[1];
    d.lfAnsiFixFont = fonts[2];
    d.iDitherFormat = BMF_32BPP;
    d.hpalDefault = p->hpal;
    copy(info, &d, info_size, sizeof d);
    return p;
}
void DrvCompletePDEV(PDEV *p, void *hdev) {
    p->hdev = hdev;
}
void DrvDisablePDEV(PDEV *p) {
    EngDeletePalette(p->hpal);
    EngFreeMem(p);
}
void DrvDisableSurface(PDEV *p) {
    idle(p);
    cursor_show(p, FALSE);
    if (p->hsurf)
        EngDeleteSurface(p->hsurf);
    if (p->shadow)
        EngUnlockSurface(p->shadow);
    if (p->hshadow)
        EngDeleteSurface(p->hshadow);
    if (p->bits)
        EngFreeMem(p->bits);
    if (p->text)
        EngFreeMem(p->text);
    p->hsurf = p->hshadow = NULL;
    p->shadow = NULL;
    p->bits = p->text = NULL;
}
void *DrvEnableSurface(PDEV *p) {
    ULONG r;
    LONG w = (LONG)p->a.width, h = (LONG)p->a.height;
    if (EngDeviceIoControl(p->driver, 0x23040c, &(ULONG){0}, 4, NULL, 0, &r)) /* IOCTL_VIDEO_SET_CURRENT_MODE */
        return NULL;
    p->bits = EngAllocMem(1, p->a.width * p->a.height * 4, TAG);
    p->text = EngAllocMem(1, TEXT_WORDS * 4, TAG);
    if (p->bits && p->text && (p->hshadow = EngCreateBitmap(w, h, w * 4, BMF_32BPP, BMF_TOPDOWN, p->bits)) &&
        EngAssociateSurface(p->hshadow, p->hdev, 0) && (p->shadow = EngLockSurface(p->hshadow)) &&
        (p->hsurf = (*__imp_EngCreateDeviceSurface)(p, 0, w, h, BMF_32BPP)) &&
        EngAssociateSurface(p->hsurf, p->hdev, HOOK_BITBLT | HOOK_COPYBITS | HOOK_TEXTOUT | HOOK_STROKEPATH | HOOK_LINETO)) {
        engine_start(p);
        return p->hsurf;
    }
    DrvDisableSurface(p);
    return NULL;
}
ULONG DrvAssertMode(PDEV *p, ULONG on) {
    if (on & 0xff)
        engine_start(p);
    else {
        idle(p);
        cursor_show(p, FALSE);
    }
    return TRUE;
}

/* DrvEnableDriver; tools/driver.ld wants this name for the entry point. */
ULONG DriverEntry(ULONG version, ULONG size, DRVENABLEDATA *out) {
    static const DRVFN table[] = {
            {INDEX_DrvEnablePDEV, DrvEnablePDEV}, {INDEX_DrvCompletePDEV, DrvCompletePDEV},
            {INDEX_DrvDisablePDEV, DrvDisablePDEV}, {INDEX_DrvEnableSurface, DrvEnableSurface},
            {INDEX_DrvDisableSurface, DrvDisableSurface}, {INDEX_DrvAssertMode, DrvAssertMode},
            {INDEX_DrvRealizeBrush, DrvRealizeBrush}, {INDEX_DrvStrokePath, DrvStrokePath}, {INDEX_DrvBitBlt, DrvBitBlt},
            {INDEX_DrvCopyBits, DrvCopyBits}, {INDEX_DrvTextOut, DrvTextOut}, {INDEX_DrvSetPointerShape, DrvSetPointerShape},
            {INDEX_DrvMovePointer, DrvMovePointer}, {INDEX_DrvLineTo, DrvLineTo}, {INDEX_DrvGetModes, DrvGetModes}};
    if (version < DDI_DRIVER_VERSION_NT4 || size < sizeof *out)
        return FALSE;
    *out = (DRVENABLEDATA){DDI_DRIVER_VERSION_NT4, sizeof table / sizeof *table, table};
    return TRUE;
}
