/* What the ATI miniport (atymini.sys) tells its display driver (atydisp.dll). Kernel addresses: only GDI can ask. */
#ifndef ATY_H
#define ATY_H
enum { IOCTL_ATY_INFO = 0x23 << 16 | 0x800 << 2 };
typedef struct {
    ULONG size;           /* of this structure: the two files belong together */
    void *registers;      /* 16 KB, little-endian */
    void *screen;         /* the first pixel; 32-bit XRGB, the card swaps the bytes of each word */
    ULONG width, height, stride;
    ULONG screen_offset;  /* of the first pixel, in video memory */
    ULONG cursor_offset;  /* 1 KB for the cursor's shape, in video memory (mapped after the screen) */
    ULONG engine_base;    /* what the 2D engine adds to an offset in video memory */
    ULONG rage128;        /* a Rage 128; 0: a Radeon */
} ATY_INFO;

/* Registers with the same place and meaning on both chips (X.Org's r128_reg.h, radeon_reg.h). */
enum {
    CRTC_GEN_CNTL = 0x50, CUR_OFFSET = 0x260, CUR_HORZ_VERT_POSN = 0x264, CUR_HORZ_VERT_OFF = 0x268, CUR_CLR0 = 0x26c,
    CUR_CLR1 = 0x270, SRC_PITCH_OFFSET = 0x1428, DST_PITCH_OFFSET = 0x142c, SRC_Y_X = 0x1434, DST_Y_X = 0x1438,
    DST_HEIGHT_WIDTH = 0x143c, DP_GUI_MASTER_CNTL = 0x146c, BRUSH_Y_X = 0x1474, DP_BRUSH_FRGD_CLR = 0x147c,
    BRUSH_DATA0 = 0x1480, CLR_CMP_CNTL = 0x15c0, DP_SRC_FRGD_CLR = 0x15d8, DP_SRC_BKGD_CLR = 0x15dc, DP_CNTL = 0x16c0,
    DP_WRITE_MASK = 0x16cc, DEFAULT_SC_BOTTOM_RIGHT = 0x16e8, SC_TOP_LEFT = 0x16ec, SC_BOTTOM_RIGHT = 0x16f0,
    HOST_DATA0 = 0x17c0, HOST_DATA_LAST = 0x17e0,
    /* Rage 128 only */
    R128_PC_NGUI_CTLSTAT = 0x184, R128_PM4_BUFFER_CNTL = 0x704, R128_AUX_SC_CNTL = 0x1660, R128_DP_DATATYPE = 0x16c4,
    R128_GUI_STAT = 0x1740, R128_SCALE_3D_CNTL = 0x1a00,
    /* Radeon only */
    RADEON_MC_FB_LOCATION = 0x148, RADEON_RBBM_STATUS = 0xe40, RADEON_RBBM_GUICNTL = 0x172c,
    RADEON_DSTCACHE_CTLSTAT = 0x342c,
};
enum { CRTC_CUR_EN = 1 << 16 };
#endif
