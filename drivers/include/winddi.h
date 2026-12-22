/* The part of Windows NT 4.0's display driver interface that atydisp uses, written from its documented layout. */
#ifndef WINDDI_H
#define WINDDI_H
#include "ntppc.h"
typedef struct {
    LONG x, y;
} POINTL;
typedef struct {
    LONG left, top, right, bottom;
} RECTL;
typedef struct {
    void *dhsurf, *hsurf, *dhpdev, *hdev;
    LONG cx, cy;
    ULONG cjBits;
    void *pvBits, *pvScan0;
    LONG lDelta;
    ULONG iUniq, iBitmapFormat;
    USHORT iType, fjBitmap;
} SURFOBJ;
typedef struct {
    ULONG iUniq;
    RECTL rclBounds;
    UCHAR iDComplexity, iFComplexity, iMode, fjOptions;
} CLIPOBJ;
typedef struct {
    ULONG iSolidColor;
    void *pvRbrush;
} BRUSHOBJ;
typedef struct {
    ULONG iUniq, flXlate;
    USHORT iSrcType, iDstType;
    ULONG cEntries, *pulXlate;
} XLATEOBJ;
typedef struct {
    POINTL ptlOrigin;
    LONG cx, cy;
    UCHAR aj[];
} GLYPHBITS;
typedef struct {
    ULONG hg;
    GLYPHBITS **pgdf; /* to a GLYPHDEF, a union of pointers */
    POINTL ptl;
} GLYPHPOS;
typedef struct {
    ULONG cGlyphs, flAccel, ulCharInc;
    RECTL rclBkGround;
    GLYPHPOS *pgp;
    WCHAR *pwszOrg;
} STROBJ;
typedef struct {
    ULONG iUniq, iFace, cxMax, flFontType;
} FONTOBJ;
typedef struct {
    ULONG c;
    RECTL r[16];
} ENUMRECTS;
typedef struct {
    ULONG iFunc;
    void *pfn;
} DRVFN;
typedef struct {
    ULONG iDriverVersion, c;
    const DRVFN *pdrvfn;
} DRVENABLEDATA;
typedef struct {
    LONG lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    UCHAR lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily;
    WCHAR lfFaceName[32];
} LOGFONTW;
typedef struct {
    ULONG flGraphicsCaps;
    LOGFONTW lfDefaultFont, lfAnsiVarFont, lfAnsiFixFont;
    ULONG cFonts, iDitherFormat;
    USHORT cxDither, cyDither;
    void *hpalDefault;
} DEVINFO;
typedef struct {
    ULONG ulVersion, ulTechnology, ulHorzSize, ulVertSize, ulHorzRes, ulVertRes, cBitsPixel, cPlanes, ulNumColors,
        flRaster, ulLogPixelsX, ulLogPixelsY, flTextCaps, ulDACRed, ulDACGreen, ulDACBlue, ulAspectX, ulAspectY,
        ulAspectXY, xStyleStep, yStyleStep, denStyleStep, ptlPhysOffset[2], szlPhysSize[2], ulNumPalReg;
    LONG ciDevice[30]; /* COLORINFO (15 values, then gammas and dye corrections): offsets 108 to 227 */
    ULONG ulDevicePelsDPI, ulPrimaryOrder, ulHTPatternSize, ulHTOutputFormat, flHTFlags, ulVRefresh, ulBltAlignment,
        ulPanningHorzRes, ulPanningVertRes;
} GDIINFO;
typedef struct {
    WCHAR dmDeviceName[32];
    USHORT dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
    ULONG dmFields;
    USHORT printer[13], dmFormName[32], dmLogPixels;
    ULONG dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency, later[8];
} DEVMODEW;
_Static_assert(sizeof(SURFOBJ) == 52 && sizeof(CLIPOBJ) == 24 && sizeof(XLATEOBJ) == 20 && sizeof(GLYPHPOS) == 16 &&
               sizeof(STROBJ) == 36 && sizeof(DEVINFO) == 296 && __builtin_offsetof(DEVINFO, iDitherFormat) == 284, "DDI");
_Static_assert(__builtin_offsetof(GDIINFO, ciDevice) == 108 && __builtin_offsetof(GDIINFO, ulPrimaryOrder) == 232 &&
               __builtin_offsetof(GDIINFO, ulVRefresh) == 248 && sizeof(GDIINFO) == 264, "GDIINFO");
_Static_assert(__builtin_offsetof(DEVMODEW, dmLogPixels) == 166 && __builtin_offsetof(DEVMODEW, dmBitsPerPel) == 168 &&
               sizeof(DEVMODEW) == 220, "DEVMODEW");

enum { DDI_DRIVER_VERSION_NT4 = 0x20000 };
enum {
    INDEX_DrvEnablePDEV, INDEX_DrvCompletePDEV, INDEX_DrvDisablePDEV, INDEX_DrvEnableSurface, INDEX_DrvDisableSurface,
    INDEX_DrvAssertMode, INDEX_DrvRealizeBrush = 12, INDEX_DrvStrokePath = 14, INDEX_DrvBitBlt = 18, INDEX_DrvCopyBits,
    INDEX_DrvTextOut = 23, INDEX_DrvSetPointerShape = 29, INDEX_DrvMovePointer, INDEX_DrvLineTo, INDEX_DrvGetModes = 41
};
enum { BMF_1BPP = 1, BMF_4BPP, BMF_8BPP, BMF_16BPP, BMF_24BPP, BMF_32BPP, BMF_TOPDOWN = 1 };
enum { STYPE_BITMAP, STYPE_DEVICE };
enum { DC_TRIVIAL, DC_RECT, DC_COMPLEX = 3 };
enum { CD_RIGHTDOWN, CD_LEFTDOWN, CD_RIGHTUP, CD_LEFTUP, CD_ANY };
enum { XO_TRIVIAL = 1, XO_TABLE = 2 };
enum { HOOK_BITBLT = 1, HOOK_TEXTOUT = 8, HOOK_STROKEPATH = 0x20, HOOK_LINETO = 0x100, HOOK_COPYBITS = 0x400 };
enum { SPS_ERROR, SPS_DECLINE, SPS_ACCEPT_NOEXCLUDE = 3 };
enum { FO_GRAY16 = 0x10000 };

#define EngAllocMem (*__imp_EngAllocMem)
NTIMPORT(void *, EngAllocMem, (ULONG flags, ULONG size, ULONG tag)); /* flag 1: zeroed */
#define EngFreeMem (*__imp_EngFreeMem)
NTIMPORT(void, EngFreeMem, (void *));
#define EngDeviceIoControl (*__imp_EngDeviceIoControl)
NTIMPORT(ULONG, EngDeviceIoControl, (void *driver, ULONG code, void *in, ULONG in_size, void *out, ULONG out_size, ULONG *));
#define EngCreatePalette (*__imp_EngCreatePalette)
NTIMPORT(void *, EngCreatePalette, (ULONG mode, ULONG colours, ULONG *, ULONG red, ULONG green, ULONG blue));
#define EngDeletePalette (*__imp_EngDeletePalette)
NTIMPORT(BOOLEAN, EngDeletePalette, (void *));
#define EngCreateBitmap (*__imp_EngCreateBitmap)
NTIMPORT(void *, EngCreateBitmap, (LONG cx, LONG cy, LONG stride, ULONG format, ULONG flags, void *bits));
NTIMPORT(void *, EngCreateDeviceSurface, (void *dhsurf, ULONG pad, LONG cx, LONG cy, ULONG format));
#define EngAssociateSurface (*__imp_EngAssociateSurface)
NTIMPORT(ULONG, EngAssociateSurface, (void *hsurf, void *hdev, ULONG hooks));
#define EngDeleteSurface (*__imp_EngDeleteSurface)
NTIMPORT(ULONG, EngDeleteSurface, (void *hsurf));
#define EngLockSurface (*__imp_EngLockSurface)
NTIMPORT(SURFOBJ *, EngLockSurface, (void *hsurf));
#define EngUnlockSurface (*__imp_EngUnlockSurface)
NTIMPORT(void, EngUnlockSurface, (SURFOBJ *));
#define EngBitBlt (*__imp_EngBitBlt)
NTIMPORT(ULONG, EngBitBlt, (SURFOBJ *, SURFOBJ *, SURFOBJ *, CLIPOBJ *, XLATEOBJ *, RECTL *, POINTL *, POINTL *, BRUSHOBJ *,
                            POINTL *, ULONG rop4));
#define EngCopyBits (*__imp_EngCopyBits)
NTIMPORT(ULONG, EngCopyBits, (SURFOBJ *, SURFOBJ *, CLIPOBJ *, XLATEOBJ *, RECTL *, POINTL *));
#define EngTextOut (*__imp_EngTextOut)
NTIMPORT(ULONG, EngTextOut, (SURFOBJ *, STROBJ *, FONTOBJ *, CLIPOBJ *, RECTL *extra, RECTL *opaque, BRUSHOBJ *fore,
                             BRUSHOBJ *back, POINTL *origin, ULONG mix));
#define EngStrokePath (*__imp_EngStrokePath)
NTIMPORT(ULONG, EngStrokePath, (SURFOBJ *, void *path, CLIPOBJ *, void *xform, BRUSHOBJ *, POINTL *, void *attributes, ULONG));
#define EngLineTo (*__imp_EngLineTo)
NTIMPORT(ULONG, EngLineTo, (SURFOBJ *, CLIPOBJ *, BRUSHOBJ *, LONG, LONG, LONG, LONG, RECTL *bounds, ULONG mix));
#define PATHOBJ_vGetBounds (*__imp_PATHOBJ_vGetBounds)
NTIMPORT(void, PATHOBJ_vGetBounds, (void *path, RECTL *fixed_28_4));
#define CLIPOBJ_cEnumStart (*__imp_CLIPOBJ_cEnumStart)
NTIMPORT(ULONG, CLIPOBJ_cEnumStart, (CLIPOBJ *, ULONG all, ULONG type, ULONG direction, ULONG limit));
#define CLIPOBJ_bEnum (*__imp_CLIPOBJ_bEnum)
NTIMPORT(ULONG, CLIPOBJ_bEnum, (CLIPOBJ *, ULONG size, void *));
#define BRUSHOBJ_pvAllocRbrush (*__imp_BRUSHOBJ_pvAllocRbrush)
NTIMPORT(void *, BRUSHOBJ_pvAllocRbrush, (BRUSHOBJ *, ULONG size));
#define BRUSHOBJ_pvGetRbrush (*__imp_BRUSHOBJ_pvGetRbrush)
NTIMPORT(void *, BRUSHOBJ_pvGetRbrush, (BRUSHOBJ *));
#define XLATEOBJ_iXlate (*__imp_XLATEOBJ_iXlate)
NTIMPORT(ULONG, XLATEOBJ_iXlate, (XLATEOBJ *, ULONG colour));
#define STROBJ_vEnumStart (*__imp_STROBJ_vEnumStart)
NTIMPORT(void, STROBJ_vEnumStart, (STROBJ *));
#define STROBJ_bEnum (*__imp_STROBJ_bEnum)
NTIMPORT(ULONG, STROBJ_bEnum, (STROBJ *, ULONG *count, GLYPHPOS **));
#endif
