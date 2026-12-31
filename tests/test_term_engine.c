/* tests/test_term_engine.c -- retro32-term (src/third_party/retro32-term/term-engine.c)
 * on the host, with the graphics.library calls it makes recorded. While
 * something covers the terminal (term_covered) and on a bitmap that is not
 * planar (RTG), it must draw only through the window's RastPort -- never
 * into the bitplanes, which then hold another window's pixels -- and
 * directly into its own area of the bitmap otherwise. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <unistd.h>
#include <exec/types.h>
#include "prefs.h"
#include "charset.h"

typedef char *STRPTR;
struct Library { UWORD lib_Version; };
struct GfxBase { struct Library LibNode; };
struct BitMap { UWORD BytesPerRow, Rows; UBYTE Flags, Depth; UWORD pad; UBYTE *Planes[8]; };
struct TextFont { UWORD tf_YSize, tf_XSize, tf_Baseline; UBYTE tf_LoChar, tf_HiChar; void *tf_CharData; UWORD tf_Modulo; void *tf_CharLoc; };
struct RastPort { struct BitMap *BitMap; UBYTE Mask, FgPen, BgPen, DrawMode; WORD cx, cy; struct TextFont *Font; struct Layer *Layer; };
struct Rectangle { WORD MinX, MinY, MaxX, MaxY; };
struct Layer { struct Layer *back; struct Rectangle bounds; };
struct Layer_Info { struct Layer *top_layer; };
struct ColorMap { int unused; };
struct ViewPort { struct ColorMap *ColorMap; };
struct Screen { WORD Width, Height; struct ViewPort ViewPort; struct RastPort RastPort; struct Layer_Info LayerInfo; };
struct Window { WORD LeftEdge, TopEdge, Width, Height; BYTE BorderLeft, BorderTop, BorderRight, BorderBottom; struct Layer *WLayer; ULONG IDCMPFlags; ULONG Flags; };
#define JAM1 0
#define JAM2 1
#define COMPLEMENT 2
#define BMA_DEPTH 4
#define BMA_FLAGS 12
#define BMF_STANDARD 8

#define W 640
#define H 256
#define BPR (W / 8)
static UBYTE planes[4][BPR * H];
static struct BitMap bm;
static struct GfxBase gfx = { { 40 } };
static struct GfxBase *GfxBase = &gfx;
static ULONG bitmapFlags = BMF_STANDARD;

/* The RastPort calls, one line each. */
static char calls[8192];
static void call(const char *fmt, long a, long b, long c, long d, long e)
{
    char line[160];
    snprintf(line, sizeof(line), fmt, a, b, c, d, e);
    if (strlen(calls) + strlen(line) < sizeof(calls))   /* a full log drops the rest */
        strcat(calls, line);
}

/* The screen's LayerInfo, as Intuition sees it: the drawing that went into
 * the planes while it was not held, and the planes as they were given back. */
static int layerLocks, bltUnlocked, blitBusy, unlockedBusy, drawsUnlocked;
static UBYTE atUnlock[4][BPR * H];
static void WaitBlit(void) { blitBusy = 0; }
static void LockLayerInfo(struct Layer_Info *li) { (void)li; layerLocks++; }
static void UnlockLayerInfo(struct Layer_Info *li)
{
    (void)li;
    assert(layerLocks > 0);
    layerLocks--;
    unlockedBusy += blitBusy;
    memcpy(atUnlock, planes, sizeof(atUnlock));
}
static ULONG GetBitMapAttr(struct BitMap *b, ULONG attr)
{
    return attr == BMA_FLAGS ? bitmapFlags : attr == BMA_DEPTH ? b->Depth : 0;
}
/* MA2-9: pens from the colour map, recorded. obtainFail makes the next
 * ones fail (-1); the pen handed out is 50 + the count so far, mod 200. */
#define TAG_END 0
#define OBP_Precision 1
#define PRECISION_EXACT 0
#define OBP_FailIfBad 2
#define PRECISION_IMAGE 1
static int obtainCalls, releaseCalls, obtainFail, obtainExactFail, obtainNearCalls;
static ULONG obtainR, obtainG, obtainB;
static LONG obtainTags[4];
/* A colour map with a limited number of free pens: obtainBudget (-1: unlimited) exact pens may be held at once;
 * past it an exact request fails and a nearest one answers the closest pen held (never an exclusive one). The RGB
 * of every pen handed out is kept (obtainRgb) so a test can read a picture back as colours. */
static int obtainBudget = -1, obtainHeld;
static unsigned long obtainRgb[256];
static unsigned char obtainLive[256];
static LONG ObtainBestPen(struct ColorMap *cm, ULONG r, ULONG g, ULONG b, ...)
{
    va_list ap;
    LONG exact, pen;
    unsigned long want = ((r >> 24) << 16) | ((g >> 24) << 8) | (b >> 24);

    (void)cm;
    obtainR = r; obtainG = g; obtainB = b;
    va_start(ap, b);                    /* the tags the caller passed: OBP_Precision p, OBP_FailIfBad f */
    obtainTags[0] = va_arg(ap, LONG); obtainTags[1] = va_arg(ap, LONG);
    obtainTags[2] = va_arg(ap, LONG); obtainTags[3] = va_arg(ap, LONG);
    va_end(ap);
    exact = obtainTags[1] == PRECISION_EXACT;
    obtainCalls++;
    if (!exact)
        obtainNearCalls++;
    if (obtainFail || (exact && obtainExactFail))
        return -1;
    if (obtainBudget >= 0 && obtainHeld >= obtainBudget) {
        long best = -1, bd = 0;
        int i;

        if (exact)
            return -1;
        for (i = 0; i < 256; i++)
            if (obtainLive[i]) {
                long dr = (long)((want >> 16) & 255) - (long)((obtainRgb[i] >> 16) & 255);
                long dg = (long)((want >> 8) & 255) - (long)((obtainRgb[i] >> 8) & 255);
                long db = (long)(want & 255) - (long)(obtainRgb[i] & 255);
                long d = dr * dr + dg * dg + db * db;
                if (best < 0 || d < bd) { best = i; bd = d; }
            }
        return best < 0 ? 0 : best;
    }
    pen = 50 + (obtainCalls - 1) % 200;
    obtainRgb[pen] = want;
    obtainLive[pen] = 1;
    obtainHeld++;
    return pen;
}
static void ReleasePen(struct ColorMap *cm, ULONG pen)
{
    (void)cm;
    releaseCalls++;
    if (pen < 256 && obtainLive[pen]) {
        obtainLive[pen] = 0;
        obtainHeld--;
    }
}
static void SetFont(struct RastPort *rp, struct TextFont *tf) { rp->Font = tf; }
static void SetAPen(struct RastPort *rp, ULONG pen) { rp->FgPen = (UBYTE)pen; }
static void SetBPen(struct RastPort *rp, ULONG pen) { rp->BgPen = (UBYTE)pen; }
static void SetDrMd(struct RastPort *rp, ULONG mode) { rp->DrawMode = (UBYTE)mode; }
static void Move(struct RastPort *rp, LONG x, LONG y) { rp->cx = (WORD)x; rp->cy = (WORD)y; }
static void Text(struct RastPort *rp, STRPTR s, ULONG n)
{
    char line[160];
    snprintf(line, sizeof(line), "Text(%d,%d fg%d bg%d \"%.*s\")\n", rp->cx, rp->cy, rp->FgPen, rp->BgPen, (int)n, s);
    if (strlen(calls) + strlen(line) < sizeof(calls))   /* a full log drops the rest (a whole screen of runs) */
        strcat(calls, line);
}
#define FB_W 700
#define FB_H 420
static UBYTE chunkyFb[FB_W * FB_H];     /* the last pen written at each pixel, 0xFF where none */
static unsigned long chunkyOff;         /* KG-REDRAW: pixels written with a pen other than the one there before */
static void RectFill(struct RastPort *rp, LONG x0, LONG y0, LONG x1, LONG y1)
{
    if (!layerLocks)
        drawsUnlocked++;
    if (rp->DrawMode == COMPLEMENT)
        call("Complement(%ld,%ld,%ld,%ld mask%ld)\n", (long)x0, (long)y0, (long)x1, (long)y1, (long)rp->Mask);
    else
        call("RectFill(%ld,%ld,%ld,%ld pen%ld)\n", (long)x0, (long)y0, (long)x1, (long)y1, (long)rp->FgPen);
    if (rp->DrawMode != COMPLEMENT) {
        LONG x, y;
        for (y = y0; y <= y1; y++)
            for (x = x0; x <= x1; x++)
                if (x >= 0 && x < FB_W && y >= 0 && y < FB_H) {
                    chunkyOff += chunkyFb[y * FB_W + x] != rp->FgPen;
                    chunkyFb[y * FB_W + x] = rp->FgPen;
                }
    }
}
/* Pictures (kitty graphics): the chunky writes, one line each with the
 * first pixel's pen. */
static int chunkyCalls;
static void WriteChunkyPixels(struct RastPort *rp, LONG x0, LONG y0, LONG x1, LONG y1, UBYTE *a, LONG mod)
{
    LONG x, y, stride = mod ? mod : x1 - x0 + 1;
    (void)rp;
    if (!layerLocks)
        drawsUnlocked++;
    chunkyCalls++;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++)
            if (x >= 0 && x < FB_W && y >= 0 && y < FB_H) {
                chunkyOff += chunkyFb[y * FB_W + x] != a[(y - y0) * stride + (x - x0)];
                chunkyFb[y * FB_W + x] = a[(y - y0) * stride + (x - x0)];
            }
    call("Chunky(%ld,%ld,%ld,%ld pen%ld)\n", (long)x0, (long)y0, (long)x1, (long)y1, (long)a[0]);
}
static LONG WritePixelArray8(struct RastPort *rp, ULONG x0, ULONG y0, ULONG x1, ULONG y1, UBYTE *a, struct RastPort *tmp)
{
    (void)tmp;
    WriteChunkyPixels(rp, (LONG)x0, (LONG)y0, (LONG)x1, (LONG)y1, a, 0);
    return 0;
}
static struct BitMap *AllocBitMap(ULONG w, ULONG h, ULONG d, ULONG f, struct BitMap *friendBm)
{
    (void)w; (void)h; (void)d; (void)f;
    return friendBm;
}
static void FreeBitMap(struct BitMap *b) { (void)b; }
/* timer.device's ReadEClock for the H2c blit timing: every read moves the
 * clock on by 7 counts, so one timed blit costs exactly 7. */
struct Device { int unused; };
struct EClockVal { ULONG ev_hi, ev_lo; };
struct Device *TimerBase;
static ULONG eclockNow, eclockStep = 7;
static ULONG ReadEClock(struct EClockVal *e)
{
    eclockNow += eclockStep;
    e->ev_hi = 0;
    e->ev_lo = eclockNow;
    return 709379;
}
static void ScrollRaster(struct RastPort *rp, LONG dx, LONG dy, LONG x0, LONG y0, LONG x1, LONG y1)
{
    char line[160];
    snprintf(line, sizeof(line), "ScrollRaster(%ld,%ld %ld,%ld,%ld,%ld bg%d)\n", (long)dx, (long)dy, (long)x0, (long)y0, (long)x1, (long)y1, rp->BgPen);
    strcat(calls, line);
}

/* The engine's blits: minterm 0xC0 copies, 0xFF sets, 0x00 clears, in the
 * planes of mask; x and w are multiples of 8. Overlaps go through a copy. */
static LONG BltBitMap(struct BitMap *s, WORD sx, WORD sy, struct BitMap *d, WORD dx, WORD dy,
                      WORD w, WORD h, UBYTE minterm, UBYTE mask, UBYTE *tmp)
{
    static UBYTE buf[BPR * H];
    WORD p, y;

    (void)tmp;
    blitBusy = 1;
    if (!layerLocks) {
        bltUnlocked++;
        drawsUnlocked++;
    }
    for (p = 0; p < 4; p++) {
        if (!(mask & (1 << p)))
            continue;
        if (minterm == 0xC0) {
            for (y = 0; y < h; y++)
                memcpy(buf + y * BPR, s->Planes[p] + (sy + y) * BPR + sx / 8, w / 8);
            for (y = 0; y < h; y++)
                memcpy(d->Planes[p] + (dy + y) * BPR + dx / 8, buf + y * BPR, w / 8);
        } else {
            for (y = 0; y < h; y++)
                memset(d->Planes[p] + (dy + y) * BPR + dx / 8, minterm == 0xFF ? 0xFF : 0x00, w / 8);
        }
    }
    return 4;
}

/* An answer to the BBS. A menu opens meanwhile when menuOnSend is set. */
static struct Layer winLayer, menuLayer;
static struct Screen screen;
static int sentLocked, menuOnSend;
static UBYTE sentBuf[256];
static int sentLen, sentCalls;
static void send_data_(const UBYTE *d, LONG n)
{
    if (sentLen + n <= (int)sizeof(sentBuf))
        memcpy(sentBuf + sentLen, d, (size_t)n);
    sentLen += (int)n;
    sentCalls++;
    sentLocked += layerLocks;
    if (menuOnSend)
        screen.LayerInfo.top_layer = &menuLayer;
}
#define send_data(d, n) send_data_((d), (n))
#include "../src/third_party/retro32-term/term-engine.c"

/* DCTelnet's side of vtbuiltin.c: its screen, the terminal window and
 * layers.library. */
static struct Library layers = { 40 };
static struct Library *LayersBase = &layers;
static struct Screen *scr = &screen;
static struct Window window, *win = &window;
/* MA3: the window title and IDCMP calls, recorded. */
#define IDCMP_MOUSEMOVE 0x10UL
#define IDCMP_RAWKEY 0x400UL
static char MainWindowTitle[] = "DCTelnet own title";
#define WFLG_BACKDROP 0x100UL
#define WFLG_GIMMEZEROZERO 0x400000UL
#define IEQUALIFIER_LSHIFT 0x0001
#define IEQUALIFIER_RSHIFT 0x0002
static char titleSet[256];
static const UBYTE *screenTitleSet;     /* (UBYTE *)-1 when the screen title stays */
static int titleCalls;
static int ledCalls;
static void SetWindowTitles(struct Window *w, UBYTE *t, UBYTE *s)
{
    (void)w;
    strcpy(titleSet, (const char *)t);
    screenTitleSet = s;
    titleCalls++;
}
static void LEDs(void) { ledCalls++; }
static void ModifyIDCMP(struct Window *w, ULONG flags) { w->IDCMPFlags = flags; }
/* DCTelnet.c's selection drag flag, and Intuition's ReportMouse recorded: it
 * sends no IDCMP_MOUSEMOVE while it is off. */
static BOOL selDragging, reportMouse;
static int reportCalls;
static void ReportMouse(BOOL on, struct Window *w) { (void)w; reportMouse = on; reportCalls++; }
/* guis.c's side: TRUE while the Modern tool bar is open (its hover). */
static BOOL toolBarHover;
static BOOL ToolBarWantsHover(void) { return toolBarHover; }
/* The built-in renderer reads the user's preferences. */
struct PrefsStruct prefs;

/* The sentinel for what VtDraw hands the glyph writer: every call is kept
 * (the column, the row, the code, the resolved pens), then drawn for real. */
#define PROBE_MAX 20000
static struct { WORD x, y; UBYTE code, fg, bg; } probe[PROBE_MAX];
static int probes;
static void probe_glyph(WORD x, UBYTE ch)
{
    if (term_cursor_busy) {         /* the cursor block or its removal: not the text */
        term_glyph(x, ch);
        return;
    }
    if (probes < PROBE_MAX) {
        probe[probes].x = x;
        probe[probes].y = cur_y;
        probe[probes].code = ch;
        probe[probes].fg = term_pen_fg;
        probe[probes].bg = term_pen_bg;
    }
    probes++;
    term_glyph(x, ch);
}
#define term_glyph(x, c) probe_glyph((x), (c))
#include "vtengine.h"
/* KG-10: the screen's display mode and its pixel aspect. modeRes is what
 * GetDisplayInfoData reports (0: the mode is unknown); aspectCalls and
 * aspectRx/Ry record what VtSetAspect handed the engine. */
struct DisplayInfo { struct { UWORD x, y; } Resolution; };
#define DTAG_DISP 0x80001000UL
#define INVALID_ID (~0UL)
static int modeRx, modeRy;
static int aspectCalls, aspectRx, aspectRy;
static ULONG testModeId = 0x29000UL;
static ULONG GetVPModeID(struct ViewPort *vp) { (void)vp; return testModeId; }
static long GetDisplayInfoData(void *h, UBYTE *buf, ULONG size, ULONG tag, ULONG id)
{
    struct DisplayInfo *di = (struct DisplayInfo *)buf;
    (void)h; (void)size; (void)id;
    assert(tag == DTAG_DISP);
    if (!modeRx)
        return 0;
    di->Resolution.x = (UWORD)modeRx;
    di->Resolution.y = (UWORD)modeRy;
    return 1;
}
static void probe_aspect(vt_term *t, int rx, int ry);
#define vt_set_pixel_aspect(t, rx, ry) probe_aspect((t), (rx), (ry))
/* The sentinel for VtOpen: what the global vtTerm is while vt_new() draws. */
static int newCalls;
static int newSawTerm;
static int newSb;                   /* the scrollback line count VtOpen handed vt_new */
static vt_term *probe_new(int cols, int rows, int sb, const vt_callbacks *cb, void *user);
#define vt_new(c, r, sb, cb, u) probe_new((c), (r), (sb), (cb), (u))
/* RMB-FREEZE-RIG2: the engine's parse of a write (a RIP picture rasterises
 * for seconds on an A500), seen from outside: how often it ran with the
 * screen's LayerInfo held, and a menu that opens meanwhile (menuOnParse). */
static int parses, feeds, parsedLocked, menuOnParse;
static UBYTE atMenu[4][BPR * H];    /* the planes as the menu opened */
static void probe_write(vt_term *t, const vt_u8 *buf, long len);
#define vt_write(t, b, n) probe_write((t), (b), (n))
static int flushes;                 /* engine draw batches: vt_write (feed + flush) and each vt_flush */
static void probe_flush(vt_term *t);
#define vt_flush(t) probe_flush((t))
static void probe_feed(vt_term *t, const vt_u8 *buf, long len);
#define vt_feed(t, b, n) probe_feed((t), (b), (n))   /* RIP Auto and active slices parse through vt_feed */
/* H4: DCTelnet.c's reopen hook and default-screen rule, as counting stubs. */
static int ripReopens, ripDefaultAsked;
static ULONG ripReopenDisplayID, ripReopenWas;
static ULONG ripReopenRenderer;
static BOOL VtRipDefaultScreen(ULONG *id, UWORD *w, UWORD *h)
{
    ripDefaultAsked++;
    *id = 0x91000UL; *w = 640; *h = 400;
    return FALSE;
}
static BOOL ripQueueReopen, ripReopenQueued;   /* a reopen is queued till the test "completes" it */
static BOOL VtReopenPending(void)
{
    return ripReopenQueued;
}
static void VtRipScreenChanged(const struct PrefsStruct *before)
{
    ripReopens++;
    if (ripQueueReopen)
        ripReopenQueued = TRUE;
    ripReopenWas = before->DisplayID;
    ripReopenDisplayID = prefs.DisplayID;
    ripReopenRenderer = prefs.State & APP_RENDERER_ALL;
}
#include "site_prefs.h"
struct SiteHandChanges handChanges;     /* DCTelnet.c's record of temporary changes */
ULONG sessionSettingsId;                /* 0: a quick connect, no entry session */
/* exec.library memory for the picture pens (AllocVec / FreeVec) */
#include <stdlib.h>
#define MEMF_ANY 0
#define MEMF_CLEAR 1
static int vecLive;
static void *AllocVec(unsigned long n, unsigned long f)
{
    vecLive++;
    return (f & MEMF_CLEAR) ? calloc(1, n) : malloc(n);
}
static void FreeVec(void *p) { vecLive--; free(p); }
/* RIP-COLOUR: DCTelnet.c's pen loading, as a recording stub: fakePen[n] is the colour the screen's pen n holds. */
static ULONG fakePen[256];
static int ripShowCalls, ripRestoreCalls;
static BOOL VtRipShowColours(const ULONG rgb[16])
{
    int i;

    ripShowCalls++;
    for (i = 0; i < 16; i++)
        fakePen[term_pen_map[i]] = rgb[i];      /* the real one writes pen i (ansiColourPens[i] on own pens) */
    return TRUE;
}
static void VtRipRestoreColours(void)
{
    ripRestoreCalls++;
}
/* The copper's Amiga side (vtcon's ca_amiga.c), never open here: the nearest pens stay. */
#include "ca_amiga.h"
/* Tests that open it get a screen of 4 colours whose pens 1-3 are the copper's. */
struct ca_win { struct CaRow row[64]; UWORD stock[4], rgb[256]; };
static ca_win fakeCopper;
static const UBYTE fakeCopperPens[3] = { 1, 2, 3 };
void ca_geometry(ca_win *c, WORD ox, WORD oy, WORD cw, WORD ch, WORD cols, WORD rows) { (void)c; (void)ox; (void)oy; (void)cw; (void)ch; (void)cols; (void)rows; }
const UBYTE *ca_pens(const ca_win *c) { (void)c; return fakeCopperPens; }
WORD ca_k(const ca_win *c) { (void)c; return 3; }
WORD ca_spare(const ca_win *c, WORD pen) { (void)c; return pen; }
WORD ca_shows(const ca_win *c, WORD pen, UWORD rgb12) { return ca_exact(c->stock, 4, fakeCopperPens, 3, pen, rgb12); }
WORD ca_row(ca_win *c, WORD y, const struct CaRow *a, const UWORD *rgb12)
{
    WORD i, same = c->row[y].n == a->n;

    for (i = 0; same && i < a->n; i++)
        same = c->row[y].col[i] == a->col[i];
    c->row[y] = *a;
    memcpy(c->rgb, rgb12, sizeof c->rgb);
    return !same;
}
WORD ca_pen(const ca_win *c, WORD y, WORD col) { (void)c; (void)y; (void)col; return -1; }
WORD ca_shown(const ca_win *c, WORD y, UWORD *rgb12)
{
    WORD i;

    memcpy(rgb12, c->stock, sizeof c->stock);
    for (i = 0; y >= 0 && i < c->row[y].n; i++)
        rgb12[fakeCopperPens[i]] = c->rgb[c->row[y].col[i]];
    return 4;
}
WORD ca_recolour(ca_win *c) { (void)c; return 0; }
void ca_scroll(ca_win *c, WORD top, WORD bottom, WORD n) { ca_shift(c->row + top, (WORD)(bottom - top), n); }
WORD ca_active(const ca_win *c) { (void)c; return 1; }
WORD ca_lit(const ca_win *c, WORD y) { return c->row[y].n != 0; }
WORD ca_flipped(ca_win *c) { (void)c; return 0; }
void ca_close(ca_win *c) { (void)c; }

/* No console renderer was up before: no page to take over. The hand-over
 * itself is tested in test_vtshadow.c. */
static vt_term *Shadow_Term(void) { return NULL; }
static BOOL Shadow_HandOver(vt_term *dst) { (void)dst; return FALSE; }

#include "../src/vtbuiltin.c"
#undef vt_write
#undef vt_flush
#undef vt_feed
static void probe_flush(vt_term *t)
{
    flushes++;
    vt_flush(t);
}
static void probe_parse_hook(void)
{
    parsedLocked += layerLocks;
    if (menuOnParse) {
        screen.LayerInfo.top_layer = &menuLayer;
        memcpy(atMenu, planes, sizeof(atMenu));
    }
}
static void probe_write(vt_term *t, const vt_u8 *buf, long len)
{
    parses++;
    flushes++;
    probe_parse_hook();
    vt_write(t, buf, len);
}
static void probe_feed(vt_term *t, const vt_u8 *buf, long len)
{
    feeds++;
    probe_parse_hook();
    vt_feed(t, buf, len);
}
#undef term_glyph
#undef vt_new
#undef vt_set_pixel_aspect
static void probe_aspect(vt_term *t, int rx, int ry)
{
    aspectCalls++;
    aspectRx = rx;
    aspectRy = ry;
    vt_set_pixel_aspect(t, rx, ry);
}
static vt_term *probe_new(int cols, int rows, int sb, const vt_callbacks *cb, void *user)
{
    newCalls++;
    newSb = sb;
    newSawTerm = vtTerm != NULL;    /* vt_new() draws through VtDraw() right here */
    return vt_new(cols, rows, sb, cb, user);
}

/* A font whose glyphs all differ: row r of character c is c ^ (r * 37). */
static UBYTE fontData[8][256];
static ULONG fontLoc[256];
static struct TextFont font = { 8, 8, 6, 0, 255, fontData, 256, fontLoc };
/* The C64's size: 16x8 cells. Row r of character c is c << 8 | (c ^ r).
 * font_extract() reads 3 bytes at each glyph's byte offset, so the last glyph
 * of the last row reads 2 bytes past the 512 of a row: one slack row. */
static UBYTE wideData[9][512];
static ULONG wideLoc[256];
static struct TextFont wide = { 8, 16, 6, 0, 255, wideData, 512, wideLoc };
static struct RastPort winRp;

/* The terminal of a 640x245 window at y = 11, under a title bar: 30 rows. */
#define TOP 11
static void setup(void)
{
    WORD c, r, p;

    for (c = 0; c < 256; c++) {
        fontLoc[c] = (ULONG)(c * 8) << 16 | 8;
        wideLoc[c] = (ULONG)(c * 16) << 16 | 16;
        for (r = 0; r < 8; r++) {
            fontData[r][c] = (UBYTE)(c ^ (r * 37));
            wideData[r][2 * c] = (UBYTE)c;
            wideData[r][2 * c + 1] = (UBYTE)(c ^ r);
        }
    }
    term_cell_source = NULL;        /* the standalone cursor until a test opens VtOpen() */
    bm.BytesPerRow = BPR; bm.Rows = H; bm.Depth = 4;
    for (p = 0; p < 4; p++) bm.Planes[p] = planes[p];
    memset(planes, 0x55, sizeof(planes));           /* "the title bar and other windows" */
    memset(&winRp, 0, sizeof(winRp));
    winRp.Mask = 0xFF;
    screen.Width = W; screen.Height = H;
    screen.RastPort.BitMap = &bm; screen.RastPort.Mask = 0xFF;
    /* the terminal window, the screen's only window: nothing over it */
    window.LeftEdge = 0; window.TopEdge = 0; window.Width = W; window.Height = H;
    window.BorderTop = TOP;
    window.WLayer = &winLayer;
    winLayer.bounds.MaxX = W - 1; winLayer.bounds.MaxY = H - 1;
    screen.LayerInfo.top_layer = &winLayer;
    /* a menu strip's layer over the terminal's top rows */
    menuLayer.back = &winLayer;
    menuLayer.bounds.MinX = 0; menuLayer.bounds.MinY = 0;
    menuLayer.bounds.MaxX = 199; menuLayer.bounds.MaxY = 40;
    layerLocks = bltUnlocked = drawsUnlocked = blitBusy = unlockedBusy = sentLocked = menuOnSend = menuOnParse = 0;
    assert(term_init_area(&screen, &winRp, 0, TOP, 0, TOP, W, H - TOP, &font) == 0);
    calls[0] = 0;
}

static void feed(const char *s)
{
    while (*s)
        term_feed((UBYTE)*s++);
    term_flush();
}

static void test_the_terminal_starts_below_the_title_bar_and_matches_the_window_rows(void)
{
    WORD p;

    setup();
    assert(term_rows == 30);                        /* 245 / 8, what DCTelnet tells the BBS */
    for (p = 0; p < 4; p++) {
        assert(planes[p][(TOP - 1) * BPR] == 0x55);  /* the bar is not drawn over */
        assert(planes[p][TOP * BPR] == 0x00);        /* the terminal is cleared from there */
    }
    feed("A");
    assert(planes[0][TOP * BPR] == 'A' && planes[0][(TOP + 1) * BPR] == ('A' ^ 37));
    assert(calls[0] == 0);                          /* direct: no RastPort call */
}

static void test_a_covered_terminal_draws_only_through_the_rastport(void)
{
    static UBYTE before[sizeof(planes)];
    int i;

    setup();
    term_covered(1);
    memcpy(before, planes, sizeof(planes));
    feed("Hello \x1b[31mred\x1b[0m");
    assert(memcmp(before, planes, sizeof(planes)) == 0);   /* (checked here too: later scrolls */
    for (i = 0; i < 30; i++)                                /*  would move a direct draw out)  */
        feed("\r\n");                               /* to the bottom and one line further */
    cursor_show();
    feed("\x1b[5;10H\x1b[2L\x1b[3P");
    assert(memcmp(before, planes, sizeof(planes)) == 0);   /* another window's pixels are untouched */
    assert(strstr(calls, "Text(0,6 fg7 bg0 \"Hello \")"));  /* runs, at the window's coordinates */
    assert(strstr(calls, "Text(48,6 fg1 bg0 \"red\")"));
    assert(strstr(calls, "ScrollRaster(0,8 0,0,639,239 bg0)\nRectFill(0,232,639,239 pen0)"));
                                  /* the line feed at the bottom, and the new row cleared (a
                                     backfill hook, not BgPen, would fill it otherwise) */
    assert(strstr(calls, "Complement(0,232,7,239 mask15)"));        /* the cursor: pen XOR 15 */
    assert(strstr(calls, "ScrollRaster(0,-16 0,32,639,239 bg0)"));   /* insert 2 lines at row 5 */
    assert(strstr(calls, "ScrollRaster(24,0 72,32,639,39 bg0)"));    /* delete 3 characters */
    assert(winRp.Mask == 0xFF);                     /* the mask is given back */
}

static void test_uncovered_again_it_draws_directly(void)
{
    setup();
    term_covered(1);
    feed("x");
    term_covered(0);
    calls[0] = 0;
    feed("\rA");
    assert(calls[0] == 0 && planes[0][TOP * BPR] == 'A');
}

static void test_an_rtg_bitmap_always_takes_the_rastport(void)
{
    static UBYTE before[sizeof(planes)];

    bitmapFlags = 0;                                /* not BMF_STANDARD: chunky */
    setup();
    term_covered(0);
    memcpy(before, planes, sizeof(planes));
    feed("rtg");
    assert(memcmp(before, planes, sizeof(planes)) == 0);
    assert(strstr(calls, "Text(0,6 fg7 bg0 \"rtg\")"));
    bitmapFlags = BMF_STANDARD;
    assert(term_init_area(&screen, NULL, 0, 0, 0, 0, W, H, &font) == 0);     /* planar, direct only */
    bitmapFlags = 0;
    assert(term_init_area(&screen, NULL, 0, 0, 0, 0, W, H, &font) != 0);     /* RTG needs a RastPort */
    bitmapFlags = BMF_STANDARD;
}

static void test_the_pen_map_colours_the_rastport_path_and_stops_direct_drawing(void)
{
    static const UBYTE pens[16] = { 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55 };

    static UBYTE before[sizeof(planes)];

    setup();
    term_set_pens(pens);            /* the Workbench's shared pens: never written as numbers */
    term_covered(0);
    memcpy(before, planes, sizeof(planes));
    feed("\x1b[1;33mY");
    assert(memcmp(before, planes, sizeof(planes)) == 0);
    assert(strstr(calls, "Text(0,6 fg51 bg40 \"Y\")"));    /* bright yellow = ANSI 11 */
    term_set_pens(NULL);
    term_covered(0);
    calls[0] = 0;
    feed("\rZ");
    assert(calls[0] == 0 && planes[0][TOP * BPR] != before[TOP * BPR]);  /* pens 0-15: direct again */
}

/* 8 bitplanes (AGA): direct drawing writes planes 0-3 only and the upper
 * planes' bits showed through (a grey background), so the RastPort draws. */
static void test_an_8_plane_screen_takes_the_rastport(void)
{
    static UBYTE before[sizeof(planes)];

    setup();
    bm.Depth = 8;
    assert(term_init_area(&screen, &winRp, 0, TOP, 0, TOP, W, H - TOP, &font) == 0);
    calls[0] = 0;
    memcpy(before, planes, sizeof(planes));
    feed("aga");
    assert(memcmp(before, planes, sizeof(planes)) == 0);
    assert(strstr(calls, "Text(0,6 fg7 bg0 \"aga\")"));
    bm.Depth = 4;
}

/* The C64 fonts (Petscii.font) have 16x8 cells: 40 columns in 640 pixels,
 * two bytes per plane row, the wrap at column 40, a cursor two bytes wide. */
static void test_a_16_pixel_font_gives_40_columns(void)
{
    setup();
    assert(term_init_area(&screen, &winRp, 0, TOP, 0, TOP, W, H - TOP, &wide) == 0);
    assert(term_cols == 40);
    feed("\x41");
    assert(planes[0][TOP * BPR] == 0x41 && planes[0][TOP * BPR + 1] == 0x41);    /* row 0: c, c ^ 0 */
    assert(planes[0][(TOP + 3) * BPR + 1] == (0x41 ^ 3));
    assert(planes[1][TOP * BPR] == 0x41);                                         /* pen 7: planes 0-2 */
    assert(planes[3][TOP * BPR] == 0x00);
    {
        int i;
        for (i = 0; i < 39; i++) feed("B");
        feed("C");                                  /* column 41: the next row */
        assert(planes[0][(TOP + 8) * BPR] == 'C');
    }
    cursor_show();
    assert(planes[0][(TOP + 8) * BPR + 2] == 0xFF && planes[0][(TOP + 8) * BPR + 3] == 0xFF);
    cursor_hide();
    term_set_font(&wide);   /* the other C64 charset: new glyphs from here, the screen stays */
    assert(planes[0][TOP * BPR] == 0x41 && term_cols == 40);
    assert(calls[0] == 0);
}

/* vt_new() draws its blank screen through VtDraw() before it returns: on a
 * second VtOpen the global vtTerm must not still be the previous engine (freed
 * in the original bug), so VtDraw finds no terminal and reads no row. */
static void test_vtopen_twice_never_draws_through_the_previous_engine(void)
{
    setup();
    memset(&prefs, 0, sizeof(prefs));
    assert(term_init_area(&screen, &winRp, 0, TOP, 0, TOP, W, H - TOP, &font) == 0);
    assert(VtOpen() == 0);
    assert(vtTerm != NULL);
    VtClose();
    assert(vtTerm == NULL);
    newCalls = 0;
    assert(VtOpen() == 0);                      /* no engine: the one open that makes one */
    assert(newCalls == 1 && newSawTerm == 0);
    assert(vtTerm != NULL);
    VtClose();
    assert(vtTerm == NULL);
}

static void vt_write_str(const char *s)
{
    VtWrite((const UBYTE *)s, (long)strlen(s));
}

/* Upstream todos: a menu opened between the look at the layers and the
 * drawing was drawn over. Intuition makes a menu's layer under the screen's
 * LayerInfo: while the terminal draws straight into the bitmap, the lock is
 * held from the look to the end of the drawing, the blitter's too. */
static void test_a_menu_cannot_open_while_the_terminal_draws_into_the_bitmap(void)
{
    int i;

    setup();
    assert(VtOpen() == 0);
    bltUnlocked = 0;                            /* (term_init_area's clear) */
    for (i = 0; i < 32; i++)
        vt_write_str("line\r\n");             /* scrolls: blits */
    assert(calls[0] == 0);                      /* drawn straight into the bitmap */
    assert(bltUnlocked == 0);                   /* every blit with the layers held */
    assert(unlockedBusy == 0);                  /* and done before they were given back */
    assert(memcmp(atUnlock, planes, sizeof(planes)) == 0);    /* nothing drawn after */
    assert(planes[0][(TOP + 29 * 8) * BPR + 1] == 0);         /* (the new bottom row, */
    assert(planes[0][(TOP + 29 * 8) * BPR] == (UBYTE)~' ');   /*  the cursor in it, drawn as ' ')   */
    assert(planes[0][(TOP + 28 * 8) * BPR] == 'l');
    assert(layerLocks == 0);
    vt_write_str("\x1b[?25l\n");     /* a scroll and no cursor: the write ends on a blit */
    assert(bltUnlocked == 0 && unlockedBusy == 0);
    VtClose();
}

static void test_a_menu_open_over_the_terminal_is_drawn_around(void)
{
    static UBYTE before[sizeof(planes)];

    setup();
    assert(VtOpen() == 0);
    screen.LayerInfo.top_layer = &menuLayer;
    memcpy(before, planes, sizeof(planes));
    vt_write_str("Hello");
    assert(memcmp(before, planes, sizeof(planes)) == 0);
    assert(strstr(calls, "\"Hello\""));
    assert(layerLocks == 0);                    /* the RastPort's layer clips: not held */
    screen.LayerInfo.top_layer = &winLayer;     /* the menu closes */
    calls[0] = 0;
    vt_write_str("\rA");
    assert(calls[0] == 0 && planes[0][TOP * BPR] == 'A');
    VtClose();
}

/* A send can wait for the network, and every window on the screen with it:
 * the layers are given back for it, and looked at again after. */
static void test_a_menu_opened_while_an_answer_is_sent_is_drawn_around(void)
{
    static UBYTE before[sizeof(planes)];

    setup();
    assert(VtOpen() == 0);
    menuOnSend = 1;
    memcpy(before, planes, sizeof(planes));
    vt_write_str("A\x1b[6nB");                  /* the BBS asks where the cursor is */
    assert(sentLocked == 0);
    assert(memcmp(before, planes, sizeof(planes)) == 0);
    assert(strstr(calls, "\"AB\""));
    assert(layerLocks == 0);
    VtClose();
}


/* RMB-FREEZE-RIG2: holding the right mouse button froze an A500 rig while a
 * RIP picture came in. Intuition opens a menu under the screen's LayerInfo;
 * VtWrite held it across the engine's whole parse, seconds per 1 KB of RIP.
 * The parse draws nothing on the screen, so it runs with the layers free;
 * they are taken for the drawing only, looked at then, so a menu that opened
 * during the parse is drawn around. */
static void test_a_menu_opens_while_a_rip_picture_is_parsed(void)
{
    setup();
    assert(VtOpen() == 0);
    parses = feeds = parsedLocked = bltUnlocked = 0;     /* (term_init_area's clear) */
    vt_write_str("Hello");
    assert(parses + feeds > 0 && parsedLocked == 0);    /* parsed (vt_write or sliced vt_feed) with the layers free */
    assert(calls[0] == 0 && bltUnlocked == 0);  /* drawn into the bitmap, held */
    assert(planes[0][TOP * BPR] == 'H');
    assert(layerLocks == 0);
    menuOnParse = 1;                            /* the right button goes down */
    calls[0] = 0;
    vt_write_str("\rWorld");
    menuOnParse = 0;
    assert(memcmp(atMenu, planes, sizeof(planes)) == 0);   /* not over the menu */
    assert(strstr(calls, "\"World\""));        /* through the RastPort */
    assert(layerLocks == 0);
    VtClose();
}

/* --- MA1: the built-in renderer as a PC ANSI terminal for BBS art --- */

/* A fresh terminal, the probe empty, the preferences at their defaults. */
static void vt_begin(void)
{
    setup();
    memset(&prefs, 0, sizeof(prefs));
    assert(VtOpen() == 0);
    probes = 0;
}

static void vt_put(const char *s)
{
    VtWrite((const UBYTE *)s, (long)strlen(s));
}

static void probe_codes(char *out, size_t max)
{
    int i;
    size_t n = 0;

    for (i = 0; i < probes && i < PROBE_MAX && n + 8 < max; i++)
        n += (size_t)snprintf(out + n, max - n, "%02X ", probe[i].code);
    out[n] = 0;
}

static void test_ma1_2_line_art_lands_in_the_grid_and_reaches_the_glyph_writer(void)
{
    char codes[256];
    int n;
    const vt_cell *row;

    vt_begin();
    vt_put("\xC9\xCD\xBB\r\n\xBA\r\n\xC8\xCD\xBC");
    probe_codes(codes, sizeof(codes));
    assert(strcmp(codes, "C9 CD BB BA C8 CD BC ") == 0);
    assert(probe[0].x == 0 && probe[0].y == 0 && probe[1].x == 1 && probe[2].x == 2);
    assert(probe[3].x == 0 && probe[3].y == 1);
    assert(probe[4].x == 0 && probe[4].y == 2 && probe[6].x == 2);
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 0x2554 && row[1].ch == 0x2550 && row[2].ch == 0x2557);
    VtClose();
}

static void test_ma1_3_blocks_and_shades_map_to_themselves_never_to_the_fallback(void)
{
    static const UBYTE want[] = { 0xDB, 0xB0, 0xB1, 0xB2, 0xDC, 0xDF };
    int i;

    vt_begin();
    vt_put("\xDB\xB0\xB1\xB2\xDC\xDF");
    assert(probes == 6);
    for (i = 0; i < 6; i++)
        assert(probe[i].code == want[i] && probe[i].code != '?');
    VtClose();
}

static void test_ma1_1_latin1_byte_reaches_the_glyph_writer_unchanged(void)
{
    vt_begin();
    vt_put("\xE9");
    assert(probes == 1 && probe[0].code == 0xE9);
    VtClose();
}

static void test_ma1_4_sixteen_colours(void)
{
    vt_begin();
    vt_put("\x1b[0;31mA");
    assert(probes == 1 && probe[0].fg == 1);
    probes = 0;
    vt_put("\x1b[1;31mA");
    assert(probes == 1 && probe[0].fg == 9);
    probes = 0;
    vt_put("\x1b[0m\x1b[1;33;44mA");
    assert(probes == 1 && probe[0].fg == 11 && probe[0].bg == 4);   /* bright yellow: ANSI order, red is 1 and 9 */
    VtClose();
}

static void expect_cursor(int x, int y);

static void test_ma1_5_6_7_ice_colours_decide_what_blink_draws_as(void)
{
    const vt_cell *row;
    int n;

    vt_begin();                                  /* default: iCE colours */
    assert(prefs.Blink == BLINK_ICE);
    vt_put("\x1b[5;44mA");
    assert(probes == 1 && probe[0].bg == 12);
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].attr & VT_ATTR_BLINK);        /* the grid keeps what was sent */
    VtClose();

    vt_begin();
    prefs.Blink = BLINK_STEADY;                  /* iCE colours off: drawn as sent */
    vt_put("\x1b[5;44mA");
    assert(probes == 1 && probe[0].bg == 4);
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].attr & VT_ATTR_BLINK);

    /* The menu toggle: the cells already on the screen are drawn again. */
    prefs.Blink = BLINK_ICE;
    probes = 0;
    VtRedraw();
    assert(probes == term_cols * term_rows && probe[0].code == 'A' && probe[0].bg == 12);
    prefs.Blink = BLINK_STEADY;
    probes = 0;
    VtRedraw();
    assert(probe[0].bg == 4);
    /* The redraw leaves the cursor where the engine has it, not on the
     * last row it drew. */
    expect_cursor(1, 0);
    VtClose();
}

static void expect_cursor(int x, int y)
{
    int cx, cy;

    vt_cursor(vtTerm, &cx, &cy);
    assert(cx == x && cy == y);
    assert(cur_x == x && cur_y == y);           /* VtSyncCursor put them there */
}

/* A1200, built-in renderer, own screen: Tool Bar on while connected reopens
 * the display (CloseDisplay/OpenDisplay). CloseConsoleDevice() freed the
 * engine and VtOpen() made a blank one: the BBS's text was gone. The engine
 * outlives the reopen; the new, shorter window (the tool bar above it) gets
 * the same cells drawn again. */
static void test_a_display_reopen_keeps_the_text_and_draws_it_again(void)
{
    const vt_cell *row;
    int n, i, seen = 0;
    char line[8];

    vt_begin();
    assert(!vtKeptText);                    /* a first open: blank, OpenDisplay() may welcome */
    vt_put("HELLO\r\nBBS");
    VtReleasePens();                        /* CloseConsoleDevice() in CloseDisplay() */
    /* the reopened window: 16 pixels lower and shorter, two rows fewer */
    assert(term_init_area(&screen, &winRp, 0, TOP + 16, 0, TOP + 16, W, H - TOP - 16, &font) == 0);
    newCalls = 0;
    probes = 0;
    assert(VtOpen() == 0);
    assert(newCalls == 0);                  /* the same engine, not a blank one */
    assert(vtKeptText);                     /* so OpenDisplay() writes no clearing welcome screen */
    assert(vt_rows(vtTerm) == term_rows && vt_cols(vtTerm) == term_cols);
    row = vt_row(vtTerm, 0, &n);
    for (i = 0; i < 5; i++) line[i] = (char)row[i].ch;
    line[5] = 0;
    assert(strcmp(line, "HELLO") == 0);
    row = vt_row(vtTerm, 1, &n);
    assert(row[0].ch == 'B' && row[2].ch == 'S');
    /* and drawn: the reopen cleared the area, the cells reach the glyph writer */
    for (i = 0; i < probes && i < PROBE_MAX; i++)
        if (probe[i].y == 0 && probe[i].x == 0 && probe[i].code == 'H') seen |= 1;
        else if (probe[i].y == 1 && probe[i].x == 2 && probe[i].code == 'S') seen |= 2;
    assert(seen == 3);
    expect_cursor(3, 1);
    VtClose();
}

/* A reopen in another display mode (PETSCII entry ends, or starts): OpenDisplay()
 * drops the engine with VtClose() first, so VtOpen() makes a blank one and the
 * welcome screen shows. A reopen in the same mode keeps (test above). */
static void test_a_reopen_in_another_display_mode_starts_blank(void)
{
    const vt_cell *row;
    int n;

    vt_begin();
    vt_put("C64 TEXT");
    VtReleasePens();
    VtClose();                              /* OpenDisplay(): the mode changed */
    assert(term_init_area(&screen, &winRp, 0, TOP, 0, TOP, W, H - TOP, &font) == 0);
    newCalls = 0;
    assert(VtOpen() == 0);
    assert(newCalls == 1);                  /* a blank engine */
    assert(!vtKeptText);                    /* so the welcome screen is written */
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 0 || row[0].ch == ' ');
    VtClose();
}

static void test_ma1_8_cursor_save_restore_position_and_erase(void)
{
    vt_begin();
    vt_put("\x1b[5;10H");
    expect_cursor(9, 4);
    vt_put("\x1b[s\x1b[1;1H");
    expect_cursor(0, 0);
    vt_put("\x1b[u");
    expect_cursor(9, 4);
    vt_put("XYZ\x1b[K");                         /* erase to the end of the line */
    expect_cursor(12, 4);
    vt_put("\x1b[2J");                           /* ANSI.SYS: clear and home */
    expect_cursor(0, 0);
    VtClose();
}

static void test_ma1_init_strings_draw_nothing_and_leave_the_cursor(void)
{
    vt_begin();
    vt_put("\x1b[20l");
    vt_put("\x1b[0 p");
    assert(probes == 0);
    expect_cursor(0, 0);
    VtClose();
}

/* MA1-9: a real BBS ANSI art file (tests/ansi_art/README names its source),
 * fed the way ConWrite feeds the engine: 1024 bytes at a time. */
static unsigned long crc32_update(unsigned long crc, const UBYTE *p, size_t n)
{
    int k;

    while (n--) {
        crc ^= *p++;
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1)));
    }
    return crc;
}

#define ART_GRID_CRC 0xD5F60475UL

static void test_ma1_9_the_sample_art_file_gives_the_known_grid(void)
{
    static UBYTE art[8192];
    FILE *f = fopen("ansi_art/up_rough_banner.ans", "rb");
    size_t len, off, end;
    unsigned long crc = 0xFFFFFFFFUL;
    int x, y, n;

    assert(f);
    len = fread(art, 1, sizeof(art), f);
    fclose(f);
    for (end = 0; end < len && art[end] != 0x1A; end++)     /* the SAUCE record follows ^Z */
        ;
    assert(end > 3000);
    vt_begin();
    for (off = 0; off < end; off += 1024)
        VtWrite(art + off, (long)(end - off < 1024 ? end - off : 1024));
    assert(probes > 0);
    for (y = 0; y < vt_rows(vtTerm); y++) {
        const vt_cell *row = vt_row(vtTerm, y, &n);

        for (x = 0; x < n; x++) {
            UBYTE b[5];
            b[0] = (UBYTE)(row[x].ch & 255); b[1] = (UBYTE)(row[x].ch >> 8);
            b[2] = (UBYTE)row[x].fg; b[3] = (UBYTE)row[x].bg; b[4] = (UBYTE)row[x].attr;
            crc = crc32_update(crc, b, sizeof(b));
        }
    }
    crc ^= 0xFFFFFFFFUL;
    assert(crc == ART_GRID_CRC);
    VtClose();
}

/* --- Font probe: UTF-8 box drawing and accents in the font's own encoding --- */

/* A terminal whose font has glyph 0xC4 as the A-diaeresis of Latin-1
 * (ibm = 0) or as the IBM horizontal line (ibm = 1), opened through VtOpen
 * with the given terminal type and character set. */
static void probe_begin(int ibm, UBYTE termType, UBYTE charset)
{
    static const UBYTE a_diaeresis[8] = { 0x66, 0x00, 0x3C, 0x66, 0x7E, 0x66, 0x66, 0x00 };
    int r;

    setup();
    for (r = 0; r < 8; r++)
        fontData[r][0xC4] = ibm ? (UBYTE)(r == 4 ? 0xFF : 0x00) : a_diaeresis[r];
    assert(term_init_area(&screen, &winRp, 0, TOP, 0, TOP, W, H - TOP, &font) == 0);
    memset(&prefs, 0, sizeof(prefs));
    prefs.State = APP_RENDERER_BUILTIN;
    prefs.TermType = termType;
    prefs.Charset = charset;
    assert(VtOpen() == 0);
    probes = 0;
    calls[0] = 0;
}

/* TRUE when row r of the first cell holds the byte b in the foreground pen 7. */
static int cell_row_is(int r, UBYTE b)
{
    return planes[0][(TOP + r) * BPR] == b && planes[1][(TOP + r) * BPR] == b &&
           planes[2][(TOP + r) * BPR] == b && planes[3][(TOP + r) * BPR] == 0;
}

/* The font decides what a decoded code point looks like. Through VtWrite:
 * a Latin-1 font gets the box line drawn, not its A-diaeresis at 0xC4; the
 * CP437 byte stream is still passed through untouched; an IBM font gets the
 * accent at its CP437 code. The rasteriser, the encoding rule and the probe
 * have their own tests; this one proves they are wired into the draw path. */
static void test_font_probe_reaches_the_grid_through_vtwrite(void)
{
    static const UBYTE a_diaeresis[8] = { 0x66, 0x00, 0x3C, 0x66, 0x7E, 0x66, 0x66, 0x00 };
    int r;

    probe_begin(0, TERMTYPE_UNIX, CHARSET_UTF8);
    vt_put("\xE2\x94\x80");                             /* U+2500 */
    for (r = 0; r < 8; r++)
        assert(cell_row_is(r, r == 4 ? 0xFF : 0x00));    /* the drawn line, not A-diaeresis */
    VtClose();

    probe_begin(0, TERMTYPE_BBS, CHARSET_CP437);
    vt_put("\xC4");                                     /* the BBS byte stays the font's glyph */
    for (r = 0; r < 8; r++)
        assert(cell_row_is(r, a_diaeresis[r]));
    VtClose();

    probe_begin(1, TERMTYPE_UNIX, CHARSET_UTF8);
    vt_put("\xC3\xA9");                                 /* U+00E9 e-acute: CP437 0x82 */
    for (r = 0; r < 8; r++)
        assert(cell_row_is(r, (UBYTE)(0x82 ^ (r * 37))));
    VtClose();
}

/* The covered terminal has no bitmap to write to: the drawn line goes out as
 * RectFill runs (the cell background, then one fg run on row 4). */
static void test_a_drawn_cell_on_a_covered_terminal_goes_out_as_rectfills(void)
{
    static UBYTE before[sizeof(planes)];

    probe_begin(0, TERMTYPE_UNIX, CHARSET_UTF8);
    screen.LayerInfo.top_layer = &menuLayer;        /* a menu strip over the terminal */
    memcpy(before, planes, sizeof(planes));
    calls[0] = 0;
    vt_put("\xE2\x94\x80");
    assert(memcmp(before, planes, sizeof(planes)) == 0);
    assert(strstr(calls, "RectFill(0,0,7,7 pen0)\nRectFill(0,4,7,4 pen7)"));
    VtClose();
}

/* --- MA2: the xterm personality, UTF-8 and the 256-colour / 24-bit pens --- */

/* A fresh Unix terminal: xterm, UTF-8 characters, the default sixteen pens. */
static void xterm_begin_on(UBYTE depth, ULONG flags)
{
    static const UWORD ansi[16] = {
        0x000, 0xA00, 0x0A0, 0xA50, 0x00A, 0xA0A, 0x0AA, 0xAAA,
        0x555, 0xF55, 0x5F5, 0xFF5, 0x55F, 0xF5F, 0x5FF, 0xFFF
    };

    setup();
    bm.Depth = depth;
    bitmapFlags = flags;
    assert(term_init_area(&screen, &winRp, 0, TOP, 0, TOP, W, H - TOP, &font) == 0);
    obtainCalls = releaseCalls = obtainFail = obtainExactFail = obtainNearCalls = 0;
    obtainBudget = -1;
    obtainHeld = 0;
    memset(obtainLive, 0, sizeof(obtainLive));
    memset(&prefs, 0, sizeof(prefs));
    prefs.State = APP_RENDERER_BUILTIN;
    prefs.TermType = TERMTYPE_UNIX;
    prefs.Charset = CHARSET_UTF8;
    memcpy(prefs.AnsiColors, ansi, sizeof(ansi));
    assert(VtOpen() == 0);
    /* The MA2 tests below assert the IBM-font mapping (UTF-8 box and blocks
     * reach term_glyph as CP437 codes); this test font's 0xC4 is not a line,
     * so the probe would say Latin-1. Force the IBM font here; the probe
     * itself is covered by the font-probe reachability test. */
    vtFontEnc = VT_ENC_CP437;
    VtApplyPersonality();
    probes = 0;
    calls[0] = 0;
}

static void xterm_begin(void)
{
    xterm_begin_on(4, BMF_STANDARD);
}

/* MA2-5 / MA2-11: the engine reads the UTF-8 bytes itself, also when a
 * sequence is split between two packets; the glyph writer gets the CP437
 * code of the code point. */
static void test_ma2_5_11_utf8_reaches_the_grid_whole_even_split_across_writes(void)
{
    int n;
    const vt_cell *row;

    xterm_begin();
    assert(Vt_EngineDecodesUtf8(&prefs));
    vt_put("\xE2\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 0x2588 && row[1].ch == ' ');
    assert(probes == 1 && probe[0].code == 0xDB);
    VtClose();

    xterm_begin();
    vt_put("\xE2");
    assert(probes == 0);                        /* half a character draws nothing */
    vt_put("\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 0x2588 && row[1].ch == ' ');
    assert(probes == 1 && probe[0].code == 0xDB && probe[0].x == 0);
    VtClose();
}

/* MA2-14 through VtWrite: Unix + IBM PC site; the first valid UTF-8 sequence
 * switches the engine for the rest of the connection, prefs untouched. */
static void unix_cp437_begin(void)
{
    VtSniffReset();
    xterm_begin();
    prefs.Charset = CHARSET_CP437;
    VtApplyPersonality();
}

static void test_ma2_14_stream_switch_to_utf8_through_vtwrite(void)
{
    int n;
    const vt_cell *row;

    unix_cp437_begin();
    vt_put("abc");
    vt_put("\xE2\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[3].ch == 0x2588 && row[4].ch == ' ');       /* full block, one cell */
    vt_put("\xE2\x96\x88");                               /* stays UTF-8 afterwards */
    row = vt_row(vtTerm, 0, &n);
    assert(row[4].ch == 0x2588);
    assert(prefs.Charset == CHARSET_CP437);                /* never saved */
    VtClose();

    unix_cp437_begin();                                    /* art first: CP437 stays */
    vt_put("\xC9\xCD\xBB");
    vt_put("\xE2\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 0x2554 && row[3].ch != 0x2588);
    VtClose();

    unix_cp437_begin();                                    /* Latin-1 text: never */
    vt_put("\xE9t\xE9");
    vt_put("\xC3\xA9");
    row = vt_row(vtTerm, 0, &n);
    assert(row[3].ch != 0xE9 || row[4].ch != ' ');
    VtClose();

    unix_cp437_begin();                                    /* new connection re-arms */
    vt_put("a\xE9\xE9");                                   /* E9 E9: invalid, decided */
    VtSniffReset();
    vt_put("\xE2\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[3].ch == 0x2588);
    VtClose();
}

/* MA2-14: a valid sequence split across two writes is not drawn as CP437 first;
 * an invalid one still shows both bytes. */
static void test_ma2_14_split_sequence_held_back_through_vtwrite(void)
{
    int n;
    const vt_cell *row;

    unix_cp437_begin();
    vt_put("abc\xE2");
    row = vt_row(vtTerm, 0, &n);
    assert(row[3].ch == ' ');                              /* lead byte not drawn yet */
    vt_put("\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[3].ch == 0x2588 && row[4].ch == ' ');
    VtClose();

    unix_cp437_begin();
    vt_put("abc\xE2");
    vt_put("A");                                           /* invalid: both bytes CP437 */
    row = vt_row(vtTerm, 0, &n);
    assert(row[3].ch == 0x0393 && row[4].ch == 'A' && row[5].ch == ' ');
    VtClose();

    unix_cp437_begin();                                    /* reset drops the held byte */
    vt_put("\xE2");
    VtSniffReset();
    vt_put("\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch != 0x2588);
    VtClose();
}

/* MA2-14: a held prefix lives only within one receive burst. The loop found no
 * more data (VtFlushHeld): a lone Latin-1/CP437 byte is drawn at once, and the
 * sniffer stays undecided; a split full block with no flush in between is whole. */
static void test_ma2_14_flush_draws_held_byte_split_block_still_whole(void)
{
    int n;
    const vt_cell *row;

    unix_cp437_begin();
    vt_put("a\xE9");
    VtFlushHeld();
    row = vt_row(vtTerm, 0, &n);
    assert(row[1].ch == 0x0398 && row[2].ch == ' ');       /* CP437 theta, column 1 */
    vt_put("\xE2\x96\x88");                               /* undecided: a valid one still switches */
    row = vt_row(vtTerm, 0, &n);
    assert(row[2].ch == 0x2588);
    VtClose();

    unix_cp437_begin();
    vt_put("a\xE2");
    vt_put("\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[1].ch == 0x2588 && row[2].ch == ' ');
    VtClose();
}

/* MA2-14: a menu change or settings apply must not undo the switch. */
static void test_ma2_14_apply_personality_keeps_the_switch(void)
{
    int n;
    const vt_cell *row;

    unix_cp437_begin();
    vt_put("\xC3\xA9");                                   /* fires */
    VtApplyPersonality();
    vt_put("\xE2\x96\x88");
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 0xE9 && row[1].ch == 0x2588);    /* same personality: no reset */
    prefs.Charset = CHARSET_LATIN1;                        /* the user's change wins */
    VtApplyPersonality();
    vt_put("\xE9");
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 0xE9);
    VtClose();
}

/* An entry session that ends (or starts) in the same personality: EndEntrySession()
 * applies the global Terminal Type again. The screen, with the session's text and
 * the disconnect note, stays; only a real personality change resets the engine. */
static void test_a_session_end_in_the_same_personality_keeps_the_text(void)
{
    int n;
    const vt_cell *row;

    vt_begin();
    vt_put("KEEPME\r\nConnection closed");
    VtApplyPersonality();                                  /* EndEntrySession() */
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 'K' && row[5].ch == 'E');
    row = vt_row(vtTerm, 1, &n);
    assert(row[0].ch == 'C');
    prefs.TermType = prefs.TermType == TERMTYPE_UNIX ? TERMTYPE_BBS : TERMTYPE_UNIX;
    VtApplyPersonality();                                  /* a real change resets */
    row = vt_row(vtTerm, 0, &n);
    assert(row[0].ch == 0 || row[0].ch == ' ');
    VtClose();
}

/* MA2-6: what the IBM font has is drawn, the rest is one '?' per cell, a wide
 * character fills its second cell with a blank. */
static void test_ma2_6_glyph_map_and_fallback(void)
{
    xterm_begin();
    vt_put("\xE2\x94\x80");                    /* U+2500 */
    assert(probes == 1 && probe[0].code == 0xC4);
    probes = 0;
    vt_put("\xC3\xA9");                         /* U+00E9 */
    assert(probes == 1 && probe[0].code == 0x82);
    probes = 0;
    vt_put("\xE2\x98\x83");                    /* U+2603: no glyph in the font */
    assert(probes == 1 && probe[0].code == '?');
    probes = 0;
    vt_put("\xE4\xB8\xAD");                    /* U+4E2D: two cells wide */
    assert(probes == 2);
    assert(probe[0].code == '?' && probe[0].x == 3);
    assert(probe[1].code == ' ' && probe[1].x == 4);
    VtClose();
}

/* MA2-8: 256-colour and 24-bit red reach the glyph writer as the same pen,
 * the nearest of the sixteen. */
static void test_ma2_8_256_colour_and_24_bit_give_the_same_pen(void)
{
    xterm_begin();
    vt_put("\x1b[38;5;196mA");
    assert(probes == 1 && probe[0].fg == 1);
    probes = 0;
    vt_put("\x1b[38;2;255;0;0mA");
    assert(probes == 1 && probe[0].fg == 1);
    probes = 0;
    vt_put("\x1b[48;5;21mA");
    assert(probes == 1 && probe[0].bg == 4);
    probes = 0;
    vt_put("\x1b[0mA");                          /* the defaults: pens 7 and 0 */
    assert(probes == 1 && probe[0].fg == 7 && probe[0].bg == 0);
    VtClose();
}

/* The colour a glyph writer slot shows on row 0 of the 4 colour screen. */
static UWORD copper_colour(UBYTE slot)
{
    UWORD shown[4];

    assert(slot >= VT_PEN_SLOT && slot < VT_PEN_SLOT + 4);
    ca_shown(&fakeCopper, 0, shown);
    return shown[slot - VT_PEN_SLOT];
}

static void test_a_4_colour_screen_shows_256_colours_through_the_copper(void)
{
    static const UWORD ansi[16] = {
        0x000, 0xA00, 0x0A0, 0xA50, 0x00A, 0xA0A, 0x0AA, 0xAAA,
        0x555, 0xF55, 0x5F5, 0xFF5, 0x55F, 0xF5F, 0x5FF, 0xFFF
    };
    int i;

    xterm_begin();
    memset(&fakeCopper, 0, sizeof(fakeCopper));
    fakeCopper.stock[1] = 0xA00;                /* a stock colour the copper replaces is not exact */
    vtCopper = &fakeCopper;
    VtCopperPalette(ansi);
    VtSetPens(NULL);
    assert(vtRowN == 4 && vtExact[0] && !vtExact[1]);
    vt_put("\x1b[38;5;208mA\x1b[31mB\x1b[38;2;0;0;255mC");
    probes = 0;
    VtDraw(NULL, 0, 0, 3, 1);
    assert(probes == 3);
    assert(copper_colour(probe[0].fg) == 0xF80);
    assert(copper_colour(probe[1].fg) == 0xA00);
    assert(copper_colour(probe[2].fg) == 0x00F);
    for (i = 0; i < 3; i++)
        assert(probe[i].bg == VT_PEN_SLOT);
    /* a new colour that takes a pen draws the whole row again */
    probes = 0;
    vt_put("\x1b[48;5;46m  ");
    assert(probes >= 5);
    probes = 0;
    VtDraw(NULL, 0, 0, 5, 1);
    assert(copper_colour(probe[4].bg) == 0x0F0);
    for (i = 0; i < 3; i++)
        assert(probe[i].fg != probe[i].bg);     /* three pens for four colours: none disappears */
    vtCopper = NULL;
    vtRowN = 0;
    VtClose();
}

/* ---- MA2-9: 24-bit colour on a true-colour (RTG) screen ---- */
static void tc_end(void)
{
    VtClose();
    bm.Depth = 4;
    bitmapFlags = BMF_STANDARD;
}

static void test_ma2_9_rtg_rgb_gets_an_obtained_pen_once_and_releases_it(void)
{
    xterm_begin_on(24, 0);
    vt_put("\x1b[38;2;18;52;86mX");
    assert(obtainCalls == 1);
    assert(obtainR == 0x12121212UL && obtainG == 0x34343434UL && obtainB == 0x56565656UL);
    assert(obtainTags[1] == PRECISION_EXACT && obtainTags[3] == 1);
    assert(probes == 1 && probe[0].fg == 16 && term_pen_map[16] == 50);
    assert(strstr(calls, "fg50 bg0"));                  /* SetAPen got the stub's pen */
    vt_put("\x1b[38;2;18;52;86mY");
    assert(obtainCalls == 1);                           /* cached */
    vt_put("\x1b[38;5;196mZ");                          /* a second colour: a second pen */
    assert(obtainCalls == 2 && probe[2].fg == 17);
    tc_end();
    assert(releaseCalls == 2);                          /* every obtained pen */
    assert(vtTcN == 0);
}

static void test_ma2_9_planar_4_bit_never_asks_for_a_pen(void)
{
    xterm_begin();
    vt_put("\x1b[38;2;255;0;0mA\x1b[38;5;21mB\x1b[31mC");
    assert(obtainCalls == 0);
    assert(probe[0].fg == Vt_PenFor(VT_COLOR_RGB | 0xFF0000UL, prefs.AnsiColors));
    assert(probe[1].fg == Vt_PenFor(21, prefs.AnsiColors));
    assert(probe[2].fg == 1);
    VtClose();
    assert(releaseCalls == 0);
    /* the contrast: the same bytes on a true-colour screen do ask */
    xterm_begin_on(24, 0);
    vt_put("\x1b[38;2;255;0;0mA");
    assert(obtainCalls == 1 && probe[0].fg == 16);
    tc_end();
}

static void test_ma2_9_a_colour_past_the_cache_falls_back_to_the_16_pen_answer(void)
{
    char seq[40];
    int i;

    xterm_begin_on(24, 0);
    for (i = 0; i < VT_TC_MAX; i++) {
        snprintf(seq, sizeof(seq), "\x1b[38;2;%d;%d;1mX", i, i / 2);
        vt_put(seq);
        calls[0] = 0;                                   /* the log is a fixed buffer */
    }
    assert(obtainCalls == VT_TC_MAX);
    probes = 0;
    vt_put("\x1b[38;2;255;0;0mX");
    assert(obtainCalls == VT_TC_MAX);                         /* the cache is full: no pen past it */
    assert(probes == 1 && probe[0].fg == Vt_PenFor(VT_COLOR_RGB | 0xFF0000UL, prefs.AnsiColors));
    tc_end();
    assert(releaseCalls == VT_TC_MAX);
}

static void test_ma2_9_a_failed_obtain_falls_back_to_the_16_pen_answer(void)
{
    xterm_begin_on(24, 0);
    obtainFail = 1;
    vt_put("\x1b[38;2;255;0;0mX");
    assert(obtainCalls == 2 && obtainNearCalls == 1 && probes == 1);   /* exact, then the nearest */
    assert(probe[0].fg == Vt_PenFor(VT_COLOR_RGB | 0xFF0000UL, prefs.AnsiColors));
    tc_end();
    assert(releaseCalls == 0);
}

/* AGA / RTG palette screens (8 planes): the same pens as true colour; a full
 * colour map answers the nearest pen (vtcon pen_rule.h), still one release. */
static void test_aga_pens_text_and_picture_on_an_8_plane_screen(void)
{
    char want[64];
    UBYTE pen;

    xterm_begin_on(8, 0);
    assert(vtTrueColour);
    vt_put("\x1b[38;5;196mA");
    assert(obtainCalls == 1 && probe[0].fg == 16 && term_pen_map[16] == 50);
    /* the picture: the engine's palette colour gets a pen of its own through VtPenFor */
    chunkyCalls = 0;
    vtImgRuns = 0;
    vt_put("\x1b[H");                    /* the picture goes at the cursor: home */
    vt_put("\033_Gf=24,s=2,v=2,a=T;/wAA/wAA/wAA/wAA\033\\");
    assert(vtImgRuns == 2 && chunkyCalls == 2);
    pen = term_pen_map[VtPenFor((vt_color)(VT_COLOR_RGB | 0xFF0000UL))];
    assert(pen == 50);                  /* FF0000 is the cell's pen from the text above, cached */
    snprintf(want, sizeof(want), "Chunky(%d,%d,%d,%d pen%d)", TERM_PX(0), TERM_PY(0), TERM_PX(0) + 1, TERM_PY(0), pen);
    assert(strstr(calls, want));
    tc_end();
    assert(releaseCalls == obtainCalls);        /* no pen leak on close */
    assert(vtTcN == 0);
}

static void test_aga_full_colour_map_takes_the_nearest_pen(void)
{
    xterm_begin_on(8, 0);
    obtainExactFail = 1;
    vt_put("\x1b[38;5;196mA");
    assert(obtainCalls == 2 && obtainNearCalls == 1);
    assert(probe[0].fg == 16 && term_pen_map[16] == 51);
    tc_end();
    assert(releaseCalls == 1);
}

static void test_aga_5_to_7_planes_get_pens_of_their_own(void)
{
    UBYTE d;

    /* the pure rule: depth, display mode, graphics.library version */
    assert(!Vt_ObtainsPens(4, 0x29000UL, 40));
    assert(Vt_ObtainsPens(5, 0x29000UL, 40) && Vt_ObtainsPens(7, 0x29000UL, 40));
    assert(Vt_ObtainsPens(8, 0x29000UL, 40) && Vt_ObtainsPens(24, 0x29000UL, 40));
    assert(!Vt_ObtainsPens(7, 0x29000UL, 39 - 1));          /* pre-V39: no ObtainBestPen */
    assert(!Vt_ObtainsPens(6, 0x800UL, 40));                /* HAM */
    assert(!Vt_ObtainsPens(6, 0x80UL, 40));                 /* Extra Half-Brite */
    for (d = 5; d <= 7; d++) {
        xterm_begin_on(d, 0);
        assert(vtTrueColour);
        vt_put("\x1b[38;5;196mA");
        assert(obtainCalls >= 1);
        assert(probe[0].fg >= 16);
        tc_end();
        assert(releaseCalls == obtainCalls);
    }
}

static void test_aga_7_plane_picture_colour_maps_to_a_pen_and_survives_a_switch(void)
{
    xterm_begin_on(7, 0);
    chunkyCalls = 0;
    vtImgRuns = 0;
    vt_put("\x1b[H");
    vt_put("\033_Gf=24,s=2,v=2,a=T;/wAA/wAA/wAA/wAA\033\\");
    assert(vtImgRuns == 2);
    assert(term_pen_map[VtPenFor((vt_color)(VT_COLOR_RGB | 0xFF0000UL))] >= 16);
    assert(obtainCalls >= 1);
    /* 8 -> 7 planes: the new screen keeps pens of its own */
    xterm_begin_on(8, 0);
    vt_put("\x1b[38;5;196mA");
    assert(vtTrueColour && probe[0].fg >= 16);
    VtReleasePens();
    bm.Depth = 7;
    assert(VtOpen() == 0);
    assert(vtTrueColour);
    tc_end();
}

static void test_aga_4_planes_ham_ehb_and_old_graphics_never_ask_for_a_pen(void)
{
    xterm_begin_on(4, 0);
    vt_put("\x1b[38;5;196mA");
    assert(!vtTrueColour && obtainCalls == 0);
    tc_end();
    testModeId = 0x800UL;                                   /* HAM */
    xterm_begin_on(6, 0);
    vt_put("\x1b[38;5;196mA");
    assert(!vtTrueColour && obtainCalls == 0);
    tc_end();
    testModeId = 0x80UL;                                    /* Extra Half-Brite */
    xterm_begin_on(6, 0);
    vt_put("\x1b[38;5;196mA");
    assert(!vtTrueColour && obtainCalls == 0);
    tc_end();
    testModeId = 0x29000UL;
    gfx.LibNode.lib_Version = 38;
    xterm_begin_on(7, 0);
    vt_put("\x1b[38;5;196mA");
    assert(!vtTrueColour && obtainCalls == 0);
    tc_end();
    gfx.LibNode.lib_Version = 40;
}

/* ---- MA3: mouse, title, bracketed paste through the real entry points ---- */
static void ma3_reset_sentinels(void)
{
    sentLen = sentCalls = titleCalls = 0;
    titleSet[0] = 0;
}

static void test_ma3_1_2_osc_title_reaches_the_window_as_latin1(void)
{
    xterm_begin();
    ma3_reset_sentinels();
    vt_put("\x1b]0;hello\x07");
    assert(titleCalls == 1 && strcmp(titleSet, "hello") == 0);          /* MA3-1 */
    vt_put("\x1b]2;two\x07");
    assert(titleCalls == 2 && strcmp(titleSet, "two") == 0);
    vt_put("\x1b]0;st\x1b\\");                                          /* ST terminator */
    assert(titleCalls == 3 && strcmp(titleSet, "st") == 0);
    vt_put("\x1b]0;caf\xC3\xA9\x07");                                    /* MA3-2: UTF-8 in, Latin-1 out */
    assert(strcmp(titleSet, "caf\xE9") == 0);
    VtClose();
}

static void test_ma3_3_title_is_restored_on_reset_and_session_end(void)
{
    xterm_begin();
    ma3_reset_sentinels();
    vt_put("\x1b]0;hello\x07");
    vt_put("\x1b" "c");                                                  /* RIS */
    assert(strcmp(titleSet, MainWindowTitle) == 0);
    vt_put("\x1b]0;again\x07");
    assert(strcmp(titleSet, "again") == 0);
    VtTitleRestore();                                                     /* the session ended */
    assert(strcmp(titleSet, MainWindowTitle) == 0);
    ma3_reset_sentinels();
    vt_put("after");                                                      /* the old title does not come back */
    assert(titleCalls == 0);
    VtClose();
}

/* LIVE A1200: on DCTelnet's own screen the window is a backdrop with no title
 * bar, so an OSC title must reach the screen bar; on Workbench it must not. */
static void test_ma3_2_title_shows_in_screen_bar_on_own_screen(void)
{
    xterm_begin();
    ma3_reset_sentinels();
    ledCalls = 0;
    window.Flags = WFLG_BACKDROP;
    vt_put("\x1b]0;own screen\x07");
    assert(titleCalls == 1 && screenTitleSet != (const UBYTE *)(size_t)0xFFFFFFFFUL && strcmp((const char *)screenTitleSet, "own screen") == 0);
    assert(ledCalls == 1);                                                /* the bar redraw erased the LEDs */
    window.Flags = 0;
    vt_put("\x1b]0;workbench\x07");
    assert(screenTitleSet == (const UBYTE *)(size_t)0xFFFFFFFFUL && ledCalls == 1);
    VtClose();
}

static void test_ma3_4_5_mouse_press_release_bytes_and_selection_fallthrough(void)
{
    xterm_begin();
    ma3_reset_sentinels();
    assert(!VtMouseOwned(FALSE));                                         /* MA3-5: no mode, selects */
    VtMouseButton(0, TRUE, 10, 5, 0);
    assert(sentCalls == 0);
    vt_put("\x1b[?1000h\x1b[?1006h");
    assert(VtMouseOwned(FALSE) && !VtMouseOwned(TRUE));                   /* Shift keeps selecting */
    VtMouseButton(0, TRUE, 10, 5, 0);                                     /* MA3-4 */
    assert(sentLen == 10 && memcmp(sentBuf, "\x1b[<0;11;6M", 10) == 0);
    sentLen = 0;
    VtMouseButton(0, FALSE, 10, 5, 0);
    assert(sentLen == 10 && memcmp(sentBuf, "\x1b[<0;11;6m", 10) == 0);
    sentLen = 0;
    VtMouseButton(2, TRUE, 10, 5, 0);
    assert(memcmp(sentBuf, "\x1b[<2;11;6M", 10) == 0);
    sentLen = 0;
    VtMouseButton(64, TRUE, 10, 5, 0);
    assert(sentLen == 11 && memcmp(sentBuf, "\x1b[<64;11;6M", 11) == 0);
    VtClose();
}

static void test_ma3_6_motion_modes_and_the_mouse_move_flag(void)
{
    xterm_begin();
    ma3_reset_sentinels();
    window.IDCMPFlags = IDCMP_RAWKEY | IDCMP_MOUSEMOVE;
    VtOpen();                                                             /* built-in: no selection to drag */
    assert(!(window.IDCMPFlags & IDCMP_MOUSEMOVE));
    vt_put("\x1b[?1000h\x1b[?1006h");
    assert(!(window.IDCMPFlags & IDCMP_MOUSEMOVE));
    vt_put("\x1b[?1002h");
    assert(window.IDCMPFlags & IDCMP_MOUSEMOVE);
    VtMouseMove(3, 3, 0);                                                 /* no button held: nothing */
    assert(sentCalls == 0);
    VtMouseButton(0, TRUE, 3, 3, 0);
    sentLen = sentCalls = 0;
    VtMouseMove(4, 3, 0);                                                 /* drag */
    assert(sentLen == 10 && memcmp(sentBuf, "\x1b[<32;5;4M", 10) == 0);
    VtMouseButton(0, FALSE, 4, 3, 0);
    sentLen = sentCalls = 0;
    VtMouseMove(5, 3, 0);
    assert(sentCalls == 0);
    vt_put("\x1b[?1002l\x1b[?1003h");
    VtMouseMove(6, 3, 0);                                                 /* ?1003: all motion */
    assert(sentLen == 10 && memcmp(sentBuf, "\x1b[<35;7;4M", 10) == 0);
    vt_put("\x1b[?1003l");
    assert(!(window.IDCMPFlags & IDCMP_MOUSEMOVE));
    VtClose();
}

/* With ?1002/?1003 on and no drag, the host got no motion reports: Intuition
 * delivers IDCMP_MOUSEMOVE only while ReportMouse is on, so it must follow the
 * mode, and a selection drag ending must not turn it off under a live mode. */
static void test_any_motion_mode_turns_report_mouse_on_without_a_drag(void)
{
    xterm_begin();
    ma3_reset_sentinels();
    window.IDCMPFlags = IDCMP_RAWKEY;
    selDragging = FALSE;
    VtOpen();
    assert(!reportMouse);
    vt_put("\x1b[?1003h");
    assert(reportMouse);
    selDragging = TRUE;                                                   /* a drag ends under the mode */
    TerminalMouseReport();
    selDragging = FALSE;
    TerminalMouseReport();
    assert(reportMouse);
    vt_put("\x1b[?1003l\x1b[?1002h");
    assert(reportMouse);
    vt_put("\x1b[?1002l");
    assert(!reportMouse);
    VtClose();
}

/* The Modern bar lights the button under the pointer from the terminal's
 * moves (the terminal keeps the focus): the built-in renderer must not drop
 * IDCMP_MOUSEMOVE while the bar is open, mouse mode or not. */
static void test_modern_tool_bar_hover_keeps_the_mouse_move_flag(void)
{
    xterm_begin();
    ma3_reset_sentinels();
    window.IDCMPFlags = IDCMP_RAWKEY | IDCMP_MOUSEMOVE;
    toolBarHover = TRUE;
    VtOpen();
    assert(window.IDCMPFlags & IDCMP_MOUSEMOVE);
    vt_put("\x1b[?1003h\x1b[?1003l");                                    /* a mode ending keeps it */
    assert(window.IDCMPFlags & IDCMP_MOUSEMOVE);
    toolBarHover = FALSE;                                                 /* the bar closed */
    TerminalMouseReport();
    assert(!(window.IDCMPFlags & IDCMP_MOUSEMOVE));
    VtClose();
}

/* The first-run screen mode crash: VtOpen() synced the mouse flags through
 * VtSyncMouseIdcmp(), which called TerminalMouseReport(), which called
 * VtSyncMouseIdcmp() again, until the stack overran. Opening the terminal with
 * a window decides ReportMouse exactly once, and the flags still follow. */
static void test_opening_the_terminal_window_sets_report_mouse_once(void)
{
    xterm_begin();
    ma3_reset_sentinels();
    window.IDCMPFlags = IDCMP_RAWKEY;
    selDragging = FALSE;
    toolBarHover = FALSE;
    reportCalls = 0;
    assert(VtOpen() == 0);
    assert(reportCalls == 1);
    assert(!reportMouse);
    reportCalls = 0;
    vt_put("\x1b[?1003h");                                              /* a write syncs once too */
    assert(reportCalls == 1);
    assert(reportMouse);
    assert(window.IDCMPFlags & IDCMP_MOUSEMOVE);
    VtClose();
}

/* --- MA4: engine scrollback for the built-in renderer --- */

#define SB_ART_ROWS 200

static void sb_begin(ULONG state, ULONG lines)
{
    setup();
    memset(&prefs, 0, sizeof(prefs));
    prefs.State = state;
    prefs.nScrollbackLines = lines;
    assert(VtOpen() == 0);
    probes = 0;
}

/* 200 numbered rows ("L001" ... "L200") through VtWrite, no trailing newline. */
static void sb_art(int rows)
{
    char line[16];
    int i;

    for (i = 1; i <= rows; i++) {
        snprintf(line, sizeof(line), "%sL%03d", i > 1 ? "\r\n" : "", i);
        vt_put(line);
    }
}

/* The text of grid row y as last drawn: the probe's glyphs of that row. */
static void sb_screen_row(int y, char out[5])
{
    int i;

    memset(out, ' ', 4);
    out[4] = 0;
    for (i = 0; i < probes && i < PROBE_MAX; i++)
        if (probe[i].y == y && probe[i].x < 4)
            out[probe[i].x] = (char)probe[i].code;
}

static void sb_expect_rows(int first)
{
    char want[8], got[5];
    int y;

    for (y = 0; y < term_rows; y++) {
        snprintf(want, sizeof(want), "L%03d", first + y);
        sb_screen_row(y, got);
        assert(strcmp(want, got) == 0);
    }
}

static void test_ma4_2_long_art_fills_the_engine_scrollback_and_only_when_asked(void)
{
    int n;
    const vt_cell *r;

    sb_begin(APP_SCROLLBACK_ENABLED, 500);
    assert(newSb == 500 && term_rows == 30);
    sb_art(SB_ART_ROWS);
    assert(vt_scrollback_lines(vtTerm) == SB_ART_ROWS - term_rows);    /* 170 */
    r = vt_row(vtTerm, -(SB_ART_ROWS - term_rows), &n);                  /* the oldest line */
    assert(r && r[0].ch == 'L' && r[1].ch == '0' && r[2].ch == '0' && r[3].ch == '1');
    r = vt_row(vtTerm, 0, &n);                                           /* grid top: row 171 */
    assert(r && r[1].ch == '1' && r[2].ch == '7' && r[3].ch == '1');
    VtClose();

    /* off by default: no scrollback memory is asked for, none is kept */
    sb_begin(0, 500);
    assert(newSb == 0);
    sb_art(SB_ART_ROWS);
    assert(vt_scrollback_lines(vtTerm) == 0);
    VtClose();
    sb_begin(APP_SCROLLBACK_ENABLED, 0);                                  /* on, zero lines */
    assert(newSb == 0);
    VtClose();

    /* the preference is read at every VtOpen (a display reopen) and on the menu
     * toggle (VtApplyScrollback): the live engine takes the new size */
    sb_begin(APP_SCROLLBACK_ENABLED, 40);
    assert(newSb == 40);
    newCalls = 0;
    prefs.State = 0;
    assert(VtOpen() == 0 && vtTermSb == 0);
    prefs.State = APP_SCROLLBACK_ENABLED;
    prefs.nScrollbackLines = 100000UL;
    VtApplyScrollback();
    assert(vtTermSb == 32767);                                           /* clamped to the engine's int */
    assert(newCalls == 0);
    VtClose();
}

/* A1200, built-in renderer, connected: Settings > ScrollBack Lines.. (or the
 * ScrollBack toggle) made a new engine (VtOpen after a full reopen): the
 * screen and the scrollback were gone. The live engine takes the new size in
 * place: the screen stays, and the newest scrollback lines that fit. */
static void test_a_scrollback_size_change_keeps_the_screen_and_the_newest_lines(void)
{
    const vt_cell *r;
    int n;

    sb_begin(APP_SCROLLBACK_ENABLED, 500);
    sb_art(SB_ART_ROWS);                                                 /* grid L171..L200, 170 back */
    VtScrollView(5);                                                     /* the user is looking back */
    newCalls = 0;
    prefs.nScrollbackLines = 40;                                         /* ScrollBack Lines.. */
    VtApplyScrollback();
    assert(newCalls == 0);                                               /* the same engine */
    assert(vtScrollOff == 0);                                            /* back on the live grid */
    assert(vt_scrollback_lines(vtTerm) == 40);
    r = vt_row(vtTerm, 0, &n);                                           /* the screen: still L171 */
    assert(r && r[1].ch == '1' && r[2].ch == '7' && r[3].ch == '1');
    r = vt_row(vtTerm, -40, &n);                                         /* the oldest kept: L131 */
    assert(r && r[1].ch == '1' && r[2].ch == '3' && r[3].ch == '1');

    /* the same through a display reopen (VtOpen): grows back, the lines stay */
    VtReleasePens();
    prefs.nScrollbackLines = 300;
    assert(VtOpen() == 0);
    assert(newCalls == 0 && vtTermSb == 300);
    assert(vt_scrollback_lines(vtTerm) == 40);
    r = vt_row(vtTerm, 0, &n);
    assert(r && r[1].ch == '1' && r[2].ch == '7' && r[3].ch == '1');
    VtClose();
}

static void test_ma4_3_shift_page_up_draws_the_previous_page_and_page_down_returns(void)
{
    char got[5];
    int i;

    sb_begin(APP_SCROLLBACK_ENABLED, 500);
    sb_art(SB_ART_ROWS);                       /* grid shows L171..L200 */
    probes = 0;
    assert(VtScrollKey(0x48, FALSE) == FALSE); /* plain Page Up belongs to the host */
    assert(probes == 0 && vtScrollOff == 0);

    assert(VtScrollKey(0x48, TRUE) == TRUE);   /* sentinel: the scrollback draw ran */
    assert(vtScrollOff == term_rows - 1 && probes == term_rows * term_cols);
    sb_expect_rows(171 - (term_rows - 1));     /* L142 .. L171 */
    assert(cursor_visible == 0);               /* no cursor in the history */

    for (i = 0; i < 20; i++)                   /* far past the top: clamped */
        VtScrollKey(0x48, TRUE);
    assert(vtScrollOff == SB_ART_ROWS - term_rows);
    probes = 0;
    VtScrollView(0);
    VtScrollKey(0x48, TRUE);                   /* already at the top: nothing redrawn */
    assert(probes == 0);
    probes = 0;
    VtScrollView(-vtScrollOff);                /* a full redraw of the top view first */
    VtScrollView(SB_ART_ROWS);
    sb_expect_rows(1);                         /* the art's first row is the top row */

    probes = 0;
    while (vtScrollOff)
        VtScrollKey(0x49, TRUE);
    probes = 0;
    VtScrollView(0);
    VtRedraw();                                /* the live grid, as the engine holds it */
    sb_expect_rows(171);
    assert(vtScrollOff == 0);

    /* output while scrolled back snaps to the live view first */
    VtScrollKey(0x48, TRUE);
    assert(vtScrollOff != 0);
    probes = 0;
    vt_put("\r\nL201");
    assert(vtScrollOff == 0);
    sb_screen_row(term_rows - 1, got);
    assert(strcmp(got, "L201") == 0);

    /* the wheel: 3 lines per click, not while a program owns the mouse */
    assert(VtScrollKey(0x7A, FALSE) == TRUE && vtScrollOff == 3);
    assert(VtScrollKey(0x7B, FALSE) == TRUE && vtScrollOff == 0);
    vt_put("\033[?1000h");
    assert(VtScrollKey(0x7A, FALSE) == FALSE && vtScrollOff == 0);
    VtClose();

    /* scrollback off: the keys are not taken, they go to the host */
    sb_begin(0, 500);
    sb_art(SB_ART_ROWS);
    assert(VtScrollKey(0x48, TRUE) == FALSE && vtScrollOff == 0);
    VtClose();
}

static void test_ma4_3_a_scrollback_line_narrower_than_the_grid_is_blank_filled(void)
{
    sb_begin(APP_SCROLLBACK_ENABLED, 500);
    sb_art(60);
    vt_resize(vtTerm, term_cols - 10, term_rows);
    probes = 0;
    VtDraw(NULL, 0, 0, term_cols, term_rows);
    assert(probes == term_rows * term_cols);
    assert(probe[term_cols - 1].code == ' ' && probe[term_cols - 1].x == term_cols - 1);
    VtClose();
}

static void test_ma4_4_the_alt_screen_leaves_the_scrollback_alone(void)
{
    int before;

    sb_begin(APP_SCROLLBACK_ENABLED, 500);
    sb_art(100);
    before = vt_scrollback_lines(vtTerm);
    assert(before == 100 - term_rows);
    vt_put("\033[?1049h");
    sb_art(SB_ART_ROWS);                       /* a full-screen program scrolling */
    assert(vt_scrollback_lines(vtTerm) == before);
    probes = 0;
    assert(VtScrollKey(0x48, TRUE) == TRUE && vtScrollOff == 0 && probes == 0);  /* nothing to show */
    vt_put("\033[?1049l");
    assert(vt_scrollback_lines(vtTerm) == before);
    VtClose();
}

/* The cursor is a solid block in ANSI bright white with the character in the
 * cell's background pen; on a white background the block is black. Only pens
 * 0-15 (the ANSI set) at any depth, so a 32 colour screen needs no extra pens
 * and the cursor on black is white, not the complement (magenta at 16). */
static void test_cursor_on_a_black_cell_is_white_at_16_and_32_colours_without_extra_pens(void)
{
    UBYTE block, text;
    int bg, p, r;

    for (bg = 0; bg < 16; bg++) {               /* every ANSI background */
        term_cursor_pens((UBYTE)bg, &block, &text);
        assert(block < 16 && text == bg);       /* ANSI pens only: nothing reserved */
        assert(block != bg);                    /* always visible */
    }
    term_cursor_pens(0, &block, &text);
    assert(block == 15 && text == 0);           /* black cell: bright white block */
    term_cursor_pens(7, &block, &text);
    assert(block == 0 && text == 7);            /* white background: black block */
    term_cursor_pens(15, &block, &text);
    assert(block == 0 && text == 15);           /* bright white background: black block */

    /* through the product's entry points, drawn straight into the planes */
    setup();
    assert(VtOpen() == 0);
    vt_write_str("A\x1b[1D");                  /* the cursor on the A, black cell */
    assert(cursor_drawn == 1);
    for (r = 0; r < 8; r++) {
        UBYTE glyph = (UBYTE)('A' ^ (r * 37));
        for (p = 0; p < 4; p++)                 /* glyph pixels pen 0, the rest pen 15 */
            assert(planes[p][(TOP + r) * BPR] == (UBYTE)~glyph);
    }
    assert(calls[0] == 0);                      /* no Complement, no RastPort call */
    cursor_hide();                              /* redrawn from the grid: white A on black */
    for (r = 0; r < 8; r++) {
        UBYTE glyph = (UBYTE)('A' ^ (r * 37));
        for (p = 0; p < 3; p++)
            assert(planes[p][(TOP + r) * BPR] == glyph);
        assert(planes[3][(TOP + r) * BPR] == 0);
    }
    cursor_show();
    vt_write_str("\x1b[47;30mB\x1b[1D");     /* white background: the block is black */
    for (r = 0; r < 8; r++) {
        UBYTE glyph = (UBYTE)('B' ^ (r * 37));
        for (p = 0; p < 4; p++)                 /* the B in pen 7 on pen 0: planes 0-2 the glyph */
            assert(planes[p][(TOP + r) * BPR] == (p < 3 ? glyph : 0));
    }
    VtClose();
}

/* KG-8: a kitty picture that reaches DCTelnet's receive path (VtWrite,
 * what ConWrite calls for the built-in renderer) is parsed and placed by
 * the engine and drawn by VtDrawImages: the sentinel counts its runs, the
 * chunky write gets the pen VtPenFor gives the picture's colour, and the
 * a=q query is answered OK through send_data. */
static void test_kg8_a_kitty_picture_through_vtwrite_is_drawn_and_a_query_answered(void)
{
    char want[64];
    UBYTE pen;

    xterm_begin();
    chunkyCalls = 0;
    vtImgRuns = 0;
    sentLen = 0;
    /* 2 x 2 red pixels, 24-bit RGB, transmitted and shown at the cursor */
    vt_put("\033_Gf=24,s=2,v=2,a=T;/wAA/wAA/wAA/wAA\033\\");
    assert(vt_kitty_placed(vtTerm) == 1);
    assert(vtImgRuns == 2);             /* kitty: one run per pixel row */
    assert(chunkyCalls == 2);
    pen = term_pen_map[VtPenFor((vt_color)(VT_COLOR_RGB | 0xFF0000UL))];
    snprintf(want, sizeof(want), "Chunky(%d,%d,%d,%d pen%d)", TERM_PX(0), TERM_PY(0), TERM_PX(0) + 1, TERM_PY(0), pen);
    assert(strstr(calls, want));
    snprintf(want, sizeof(want), "Chunky(%d,%d,%d,%d pen%d)", TERM_PX(0), TERM_PY(0) + 1, TERM_PX(0) + 1, TERM_PY(0) + 1, pen);
    assert(strstr(calls, want));
    /* the support query: answered, nothing placed */
    vt_put("\033_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\033\\");
    assert(sentLen > 0 && sentLen < (int)sizeof(sentBuf));
    assert(sentLen == 12 && memcmp(sentBuf, "\033_Gi=31;OK\033\\", 12) == 0);
    assert(vt_kitty_placed(vtTerm) == 1);
}

/* KG-SCROLL: a kitty picture scrolling up (the LiveChat door writes a line at the bottom of the scroll region
 * for every step). Each damaged row used to be painted with its text cells (the black background) and the
 * picture blitted over them, so every picture row showed black for a moment: bands moving down the picture.
 * A cell the opaque picture covers whole is not painted under it. */
static int kgs_text_on_picture(void)
{
    int i, n = 0;

    for (i = 0; i < probes && i < PROBE_MAX; i++) {
        int m;
        const vt_cell *c = vt_row(vtTerm, probe[i].y, &m);

        if (c && probe[i].x < m && (c[probe[i].x].pad & VT_CELL_IMAGE))
            n++;
    }
    return n;
}

static void test_kgs_a_scrolling_opaque_picture_is_not_painted_over_its_text_cells(void)
{
    int step, row;
    char buf[1024];

    xterm_begin();
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    /* store the picture (80 x 80 red) and show it over 10 rows at row 3, as the door does */
    {   /* 80 x 80 red pixels, 24-bit RGB (every pixel is "/wAA"), in chunks of 4000 characters */
        int left = 80 * 80 * 4, first = 1;

        while (left > 0) {
            int n = left > 4000 ? 4000 : left, k;
            char chunk[4200];

            snprintf(chunk, sizeof(chunk), first ? "\033_Gf=24,s=80,v=80,a=t,i=7,q=2,m=%d;" : "\033_Gm=%d;", left > n);
            for (k = 0; k < n; k += 4)
                strcat(chunk, "/wAA");
            strcat(chunk, "\033\\");
            vt_put(chunk);
            left -= n;
            first = 0;
        }
    }
    vt_put("\033[3;1H\033_Ga=p,i=7,c=10,r=10,C=1,q=2\033\\");
    assert(vtImgRuns > 0);
    for (step = 0; step < 6; step++) {
        /* one step of the door: the log is repainted a row higher, the placement deleted, placed again */
        probes = 0;
        chunkyCalls = 0;
        vtImgRuns = 0;
        buf[0] = 0;
        for (row = 3; row < 13; row++)
            snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), "\033[%d;1Hlog line %d of the chat", row, step * 10 + row);
        strcat(buf, "\033_Ga=d,d=i,i=7,q=2\033\\");
        snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), "\033[%d;1H\033_Ga=p,i=7,c=10,r=10,C=1,q=2\033\\", 3);
        vtImgFills = 0;
        vt_put(buf);
        /* none of the 100 cells the picture covers whole is painted; the text beside it still is */
        assert(kgs_text_on_picture() == 0);
        {
            int i, beside = 0;

            for (i = 0; i < probes && i < PROBE_MAX; i++)
                if (probe[i].x >= 10 && probe[i].y >= 2 && probe[i].y < 12)
                    beside++;
            assert(beside > 0);
        }
        assert(chunkyCalls + (int)vtImgFills >= 80);       /* and the picture is drawn whole */
    }
    {   /* the final frame: every pixel of the picture is its red */
        int x, y;
        UBYTE pen = chunkyFb[TERM_PY(2) * FB_W + TERM_PX(0)];

        assert(pen != 0xFF);
        for (y = 0; y < 80; y++)
            for (x = 0; x < 80; x++)
                assert(chunkyFb[(TERM_PY(2) + y) * FB_W + TERM_PX(0) + x] == pen);
    }
    VtClose();
}

/* KG-32: a kitty picture on a 5-plane palette screen with 12 free pens (pens 0-19 are DCTelnet's, PEN_EXCLUSIVE).
 * Handing the picture's palette out first-come showed the colours of its top rows only; the shared picker
 * (pic_pens.h) gives the 12 pens to the colours covering most of the picture and dithers every pixel onto
 * {the 16 ANSI pens + those 12}. Driven through VtWrite. Sentinels: vtPicPicks (pp_pick ran for the picture),
 * vtImgRuns (the chunky writes). SMPTE 75% bars, 16 x 16 pixels a bar: the mean colour of each bar, read back from
 * the pens written, is within BAR_ERR (per channel, 0-255) of the bar's colour. */
#define KG32_W 128
#define KG32_H 16
#define KG32_BAR_ERR 8
static void kg32_b64(char *out, const unsigned char *in, int n)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int i;

    for (i = 0; i < n; i += 3) {
        unsigned long v = (unsigned long)in[i] << 16 | (i + 1 < n ? (unsigned long)in[i + 1] << 8 : 0) |
                          (i + 2 < n ? in[i + 2] : 0);
        *out++ = t[(v >> 18) & 63];
        *out++ = t[(v >> 12) & 63];
        *out++ = i + 1 < n ? t[(v >> 6) & 63] : '=';
        *out++ = i + 2 < n ? t[v & 63] : '=';
    }
    *out = 0;
}

/* KG-REDRAW: the LiveChat door's picture (kitty-graphics.util.ts: a=t,f=100,i=N,c=,r= stored, then
 * a=p,i=N,c=20,r=10,p=1,C=1,q=2 at a cell; a picture of any pixel size, scaled to the cells), here as opaque
 * 32-bit RGBA of 100 x 75 (PNG decodes to the same). Redraws that do not move it: the menu bar on row 1, the input
 * box border on rows 22-24, and the door's place again of the same placement at the same cell. Counted per redraw:
 * text cells painted on the picture's cells, picture runs blitted, and picture pixels changed in the frame. */
static int kgr_fb_changed(const UBYTE *snap, int col0, int row0, int wpx, int hpx)
{
    int x, y, n = 0;

    for (y = 0; y < hpx; y++)
        for (x = 0; x < wpx; x++) {
            long o = (long)(TERM_PY(row0) + y) * FB_W + TERM_PX(col0) + x;

            n += chunkyFb[o] != snap[o];
        }
    return n;
}

static void test_kgr_a_redraw_beside_a_door_picture_does_not_repaint_it(void)
{
    static unsigned char raw[100 * 75 * 4];
    static char b64[sizeof(raw) / 3 * 4 + 8], msg[4200];
    static UBYTE snap[sizeof(chunkyFb)];
    int i, n, off, step;
    const char *redraw[3];

    xterm_begin_on(5, 0);                       /* native chipset: 5 planes, 12 pens free for the picture's picker */
    assert(vtTrueColour && vtPicPens);
    obtainBudget = 12;
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    for (i = 0; i < 100 * 75; i++) {       /* an opaque photo-like ramp */
        raw[i * 4] = (unsigned char)(i % 100 * 2);
        raw[i * 4 + 1] = (unsigned char)(i / 100 * 3);
        raw[i * 4 + 2] = (unsigned char)(255 - i % 100 * 2);
        raw[i * 4 + 3] = 255;
    }
    kg32_b64(b64, raw, (int)sizeof(raw));
    n = (int)strlen(b64);
    for (off = 0; off < n; off += 4000) {
        int take = n - off > 4000 ? 4000 : n - off;

        if (!off)
            snprintf(msg, sizeof(msg), "\033_Ga=t,f=32,s=100,v=75,i=1,c=20,r=10,q=2,m=%d;", off + take < n);
        else
            snprintf(msg, sizeof(msg), "\033_Gm=%d;", off + take < n);
        strncat(msg, b64 + off, (size_t)take);
        strcat(msg, "\033\\");
        calls[0] = 0;                           /* Text() logs every run unchecked */
        vt_put(msg);
    }
    calls[0] = 0;
    vt_put("\033[8;25H\033_Ga=p,i=1,c=20,r=10,p=1,C=1,q=2\033\\");
    assert(vtImgRuns > 0);
    redraw[0] = "\033[1;1H\033[1;37;44m File  Rooms  Users  Help \033[0m\033[1;60H\033[33m*\033[0m";
    redraw[1] = "\033[22;1H\033[36m+----------\033[22;12H----------+\033[23;1H|\033[23;74H|\033[24;1H+--------+\033[0m";
    redraw[2] = "\033[8;25H\033_Ga=p,i=1,c=20,r=10,p=1,C=1,q=2\033\\";
    for (step = 0; step < 3; step++) {
        int text, runs, changed;

        memcpy(snap, chunkyFb, sizeof(chunkyFb));
        probes = 0;
        vtImgRuns = 0;
        vtImgFills = 0;
        chunkyOff = 0;
        calls[0] = 0;
        vt_put(redraw[step]);
        text = kgs_text_on_picture();
        runs = (int)vtImgRuns + (int)vtImgFills;
        changed = kgr_fb_changed(snap, 24, 7, 20 * 8, 10 * 8);
        printf("KG-REDRAW step %d: text cells on picture %d, picture runs %d, picture pixels changed %d, pixels written off-picture %lu\n", step,
               text, runs, changed, chunkyOff);
        assert(chunkyOff == 0);
        assert(text == 0);
        assert(changed == 0);
    }
    VtClose();
}

/* KG-FOCUS: the LiveChat door's picture (rows 8-17, cols 25-76, 1-based) and the two focus clicks the board
 * recorded (thoughts/shared/research/2026-11-12-livechat-focus-picture.md): a click on the chat log's border, then
 * one in the input box. Each repaints only the log border ('|' at cols 23 and 80 on the picture's rows, xterm
 * colour 255 or 204), the input box and the menu bar: no kitty command, no erase, nothing in the picture's cells.
 * After each, every picture pixel keeps its pen, and every pen the picture uses keeps its colour. */
static const char kfp_border_click[] =
    "\033[23;2H\033[0;49;38;5;255m                                                                        "
    "\033[2;23H\033[0;49;38;5;255m.-\033[2;31H-------------------------------------------------.\033[3;23H"
    "|\033[3;80H|\033[4;23H|\033[4;80H|\033[5;23H|\033[5;80H|\033[6;23H|\033[6;80H|\033[7;23H|\033[7;80H|\033"
    "[8;23H|\033[8;80H|\033[9;23H|\033[9;80H|\033[10;23H|\033[10;80H|\033[11;23H|\033[11;80H|\033[12;23H|\033"
    "[12;80H|\033[13;23H|\033[13;80H|\033[14;23H|\033[14;80H|\033[15;23H|\033[15;80H|\033[16;23H|\033[16;8"
    "0H|\033[17;23H|\033[17;80H|\033[18;23H|\033[18;80H|\033[19;23H|\033[19;80H|\033[20;23H|\033[20;80H|\033"
    "[21;23H`--------------------------------------------------------'\033[22;1H\033[0;49;38;5;204m.-\033["
    "22;12H--------------------------------------------------------------.\033[23;1H|\033[23;74H|\033[24;1"
    "H`------------------------------------------------------------------------'\033[1;47H\033[0;48;5;204;"
    "38;5;204m /\033[1;46H\033[0;48;5;204;38;5;204m /\033[1;45H\033[0;48;5;204;38;5;204m /\033[1;44H\033[0"
    ";48;5;204;38;5;204m /\033[1;43H\033[0;48;5;204;38;5;204m /\033[1;42H\033[0;48;5;204;38;5;204m /\033[1"
    ";41H\033[0;48;5;204;38;5;204m /\033[1;40H\033[0;48;5;204;38;5;204m /\033[1;39H\033[0;48;5;204;38;5;20"
    "4m /";

static const char kfp_input_click[] =
    "\033[2;23H\033[0;49;38;5;204m.-\033[2;31H-------------------------------------------------.\033[3;23H"
    "|\033[3;80H|\033[4;23H|\033[4;80H|\033[5;23H|\033[5;80H|\033[6;23H|\033[6;80H|\033[7;23H|\033[7;80H|\033"
    "[8;23H|\033[8;80H|\033[9;23H|\033[9;80H|\033[10;23H|\033[10;80H|\033[11;23H|\033[11;80H|\033[12;23H|\033"
    "[12;80H|\033[13;23H|\033[13;80H|\033[14;23H|\033[14;80H|\033[15;23H|\033[15;80H|\033[16;23H|\033[16;8"
    "0H|\033[17;23H|\033[17;80H|\033[18;23H|\033[18;80H|\033[19;23H|\033[19;80H|\033[20;23H|\033[20;80H|\033"
    "[21;23H`--------------------------------------------------------'\033[22;1H\033[0;49;38;5;255m.-\033["
    "22;12H--------------------------------------------------------------.\033[23;1H|\033[0;7;104;37m \033"
    "[0;104;37m                                                                       \033[0;49;38;5;255m|"
    "\033[24;1H`------------------------------------------------------------------------'\033[1;38H\033[0;"
    "48;5;204;38;5;204m /\033[1;69H \033[1;37H\033[0;48;5;204;38;5;204m /\033[1;68H /\033[1;37H\033[0;48;5"
    ";204;38;5;204m/\033[1;67H /\033[1;66H\033[0;48;5;204;38;5;204m /\033[1;65H\033[0;48;5;204;38;5;204m /"
    "\033[1;64H\033[0;48;5;204;38;5;204m /\033[1;63H\033[0;48;5;204;38;5;204m /\033[1;62H\033[0;48;5;204;3"
    "8;5;204m /\033[1;61H\033[0;48;5;204;38;5;204m /";

static int kfp_pens_changed(const UBYTE *snap, const unsigned long *rgb, const unsigned char *live)
{
    int x, y, n = 0;

    for (y = 0; y < 10 * 8; y++)
        for (x = 0; x < 52 * 8; x++) {
            long o = (long)(TERM_PY(7) + y) * FB_W + TERM_PX(24) + x;
            UBYTE p = snap[o];

            if (live[p] && (!obtainLive[p] || obtainRgb[p] != rgb[p]))
                n++;
        }
    return n;
}

static int kfpFails;
static void kfp_run_v(UBYTE depth, ULONG flags, int budget, const char *bsuf, const char *isuf, int chunk, int alpha);

static void kfp_put(const char *a, const char *b, int chunk)
{
    static char all[4096];
    long n, off;

    snprintf(all, sizeof(all), "%s%s", a, b ? b : "");
    n = (long)strlen(all);
    for (off = 0; off < n; off += chunk) {
        calls[0] = 0;
        VtWrite((const UBYTE *)all + off, n - off > chunk ? chunk : n - off);
    }
}

static void kfp_run(UBYTE depth, ULONG flags, int budget)
{
    kfp_run_v(depth, flags, budget, NULL, NULL, 100000, 255);
}

static void kfp_run_v(UBYTE depth, ULONG flags, int budget, const char *bsuf, const char *isuf, int chunk, int alpha)
{
    static unsigned char raw[100 * 75 * 4];
    static char b64[sizeof(raw) / 3 * 4 + 8], msg[4200];
    static UBYTE snap[sizeof(chunkyFb)];
    static unsigned long rgb[256];
    static unsigned char live[256];
    int i, n, off, step;
    const char *click[2];

    xterm_begin_on(depth, flags);
    obtainBudget = budget;
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    calls[0] = 0;
    vt_put(kfp_input_click);                    /* the door's screen before the picture: the input box has focus */
    for (i = 0; i < 100 * 75; i++) {
        raw[i * 4] = (unsigned char)(i % 100 * 2);
        raw[i * 4 + 1] = (unsigned char)(i / 100 * 3);
        raw[i * 4 + 2] = (unsigned char)(255 - i % 100 * 2);
        raw[i * 4 + 3] = (unsigned char)(i % 100 < 10 || i / 100 < 5 ? alpha : 255);
    }
    kg32_b64(b64, raw, (int)sizeof(raw));
    n = (int)strlen(b64);
    for (off = 0; off < n; off += 4000) {
        int take = n - off > 4000 ? 4000 : n - off;

        if (!off)
            snprintf(msg, sizeof(msg), "\033_Ga=t,f=32,s=100,v=75,i=1,q=2,m=%d;", off + take < n);
        else
            snprintf(msg, sizeof(msg), "\033_Gm=%d;", off + take < n);
        strncat(msg, b64 + off, (size_t)take);
        strcat(msg, "\033\\");
        calls[0] = 0;
        vt_put(msg);
    }
    calls[0] = 0;
    vtImgRuns = 0;
    vt_put("\0337\033[8;25H\033_Ga=p,i=1,c=52,r=10,p=1,C=1,q=2\033\\\0338");
    assert(vtImgRuns > 0);
    click[0] = kfp_border_click;
    click[1] = kfp_input_click;
    for (step = 0; step < 4; step++) {
        int text, changed, recoloured;

        memcpy(snap, chunkyFb, sizeof(chunkyFb));
        memcpy(rgb, obtainRgb, sizeof(rgb));
        memcpy(live, obtainLive, sizeof(live));
        probes = 0;
        vtImgRuns = 0;
        vtImgFills = 0;
        chunkyOff = 0;
        calls[0] = 0;
        kfp_put(click[step & 1], (step & 1) ? isuf : bsuf, chunk);
        text = kgs_text_on_picture();
        changed = kgr_fb_changed(snap, 24, 7, 52 * 8, 10 * 8);
        recoloured = kfp_pens_changed(snap, rgb, live);
        printf("KG-FOCUS depth %d alpha %d chunk %d step %d (%s click): text cells on picture %d, picture runs %d, pixels changed %d, "
               "pixels whose pen changed colour %d\n", depth, alpha, chunk, step, (step & 1) ? "input" : "border", text,
               (int)vtImgRuns + (int)vtImgFills, changed, recoloured);
        kfpFails += (alpha == 255 && text != 0) || changed != 0 || recoloured != 0;
    }
    VtClose();
}

static void test_kfp_the_door_focus_clicks_leave_its_picture_shown(void)
{
    kfp_run(5, 0, 12);                          /* native chipset: 5 planes, 12 pens free for the picture's picker */
    kfp_run(4, BMF_STANDARD, -1);
    kfp_run(6, 0, 44);
    kfp_run(7, 0, 108);
    kfp_run(8, 0, 236);
    kfp_run(24, 0, -1);
    kfp_run_v(8, 0, 236, "\033[?25l", "\033[23;3H\033[?25h", 100000, 255);
    kfp_run_v(5, 0, 12, "\033[?25l", "\033[23;3H\033[?25h", 100000, 255);
    kfp_run_v(8, 0, 236, "\033[12;30H\033[?25h", "\033[23;3H", 100000, 255);
    kfp_run_v(8, 0, 236, NULL, NULL, 61, 255);
    kfp_run_v(8, 0, 236, NULL, NULL, 100000, 0);
    kfp_run_v(5, 0, 12, NULL, NULL, 100000, 0);
    assert(kfpFails == 0);
}

static const unsigned char kg32_bars[8][3] = {
    {191, 191, 191}, {191, 191, 0}, {0, 191, 191}, {0, 191, 0}, {191, 0, 191}, {191, 0, 0}, {0, 0, 191}, {0, 0, 0}
};

/* send a KG32_W x h picture as id (24-bit RGB, transmitted and shown at the cursor, chunked) */
static void kg32_send_rgb(int id, const unsigned char *raw, int h)
{
    static char b64[KG32_W * 32 * 4 + 16], msg[4200];
    int off, len;

    kg32_b64(b64, raw, KG32_W * h * 3);
    len = (int)strlen(b64);
    for (off = 0; off < len; off += 4000) {
        int n = len - off < 4000 ? len - off : 4000, more = off + n < len;
        if (off == 0)
            snprintf(msg, sizeof(msg), "\033_Gf=24,s=%d,v=%d,i=%d,a=T,m=%d;", KG32_W, h, id, more);
        else
            snprintf(msg, sizeof(msg), "\033_Gm=%d;", more);
        {
            size_t h = strlen(msg);

            memcpy(msg + h, b64 + off, (size_t)n);
            memcpy(msg + h + n, "\033\\", 3);
            VtWrite((const UBYTE *)msg, (long)(h + (size_t)n + 2));
        }
    }
}

/* send the bars as picture id */
static void kg32_send(int id)
{
    static unsigned char raw[KG32_W * KG32_H * 3];
    int x, y;

    for (y = 0; y < KG32_H; y++)
        for (x = 0; x < KG32_W; x++)
            memcpy(raw + (y * KG32_W + x) * 3, kg32_bars[x / 16], 3);
    kg32_send_rgb(id, raw, KG32_H);
}

static unsigned long kg32_pen_rgb(UBYTE pen)
{
    UWORD c;

    if (pen < 16) {
        c = prefs.AnsiColors[pen];
        return ((unsigned long)((c >> 8) & 15) * 17UL << 16) | ((unsigned long)((c >> 4) & 15) * 17UL << 8) |
               (unsigned long)(c & 15) * 17UL;
    }
    assert(obtainLive[pen]);            /* a pen the picture shows is one the screen still holds */
    return obtainRgb[pen];
}

static int kg32_worst_bar_error(void)
{
    int bar, x, y, c, worst = 0;

    for (bar = 0; bar < 8; bar++) {
        long sum[3] = {0, 0, 0};

        for (y = 0; y < KG32_H; y++)
            for (x = bar * 16; x < bar * 16 + 16; x++) {
                unsigned long rgb = kg32_pen_rgb(chunkyFb[(TERM_PY(0) + y) * FB_W + TERM_PX(0) + x]);
                sum[0] += (rgb >> 16) & 255;
                sum[1] += (rgb >> 8) & 255;
                sum[2] += rgb & 255;
            }
        for (c = 0; c < 3; c++) {
            int e = (int)(sum[c] / 256) - kg32_bars[bar][c];
            if (e < 0)
                e = -e;
            if (e > worst)
                worst = e;
        }
    }
    return worst;
}

static void test_kg32_a_picture_on_a_5_plane_screen_with_12_free_pens_keeps_its_colours(void)
{
    int err;
    unsigned placed0;

    xterm_begin_on(5, 0);
    placed0 = (unsigned)vt_kitty_placed(vtTerm);
    assert(vtTrueColour && vtPicPens);
    obtainBudget = 12;                          /* the colour map's free pens */
    memset(chunkyFb, 0, sizeof(chunkyFb));
    chunkyCalls = 0;
    vtImgRuns = 0;
    vtPicPicks = 0;
    vt_put("\x1b[H");
    kg32_send(1);
    assert(vt_kitty_placed(vtTerm) == placed0 + 1);
    assert(vtPicPicks == 1);                    /* the shared picker ran for it */
    assert(vtImgRuns > 0 && chunkyCalls > 0);
    assert(obtainHeld <= 12 + vtTcN);
    err = kg32_worst_bar_error();
    printf("kg32: worst bar mean error %d of 255 (bound %d), pens held %d\n", err, KG32_BAR_ERR, obtainHeld);
    assert(err <= KG32_BAR_ERR);

    /* the same id again replaces the picture: the old pens go back, new ones are taken */
    vt_put("\x1b[H");
    kg32_send(1);
    assert(vtPicPicks == 2);
    assert(obtainHeld <= 12 + vtTcN);
    assert(kg32_worst_bar_error() <= KG32_BAR_ERR);

    /* delete all pictures: every pen of the set goes back (text pens: none in this test) */
    vt_put("\033_Ga=d,d=A\033\\");
    VtRedraw();
    assert(obtainHeld == vtTcN);                /* only the text cache holds pens now */
    assert(vecLive == 0);

    /* the next picture gets the pens again */
    vt_put("\x1b[H");
    kg32_send(2);
    assert(vtPicPicks == 3 && obtainHeld > vtTcN && obtainHeld <= 12 + vtTcN);
    assert(kg32_worst_bar_error() <= KG32_BAR_ERR);
    tc_end();
    assert(obtainHeld == 0 && vecLive == 0);    /* closing the screen gives them back */
}

/* The owner's bug: a many-colour picture on a 5-plane screen looked like 16 colours because the pens went to the
 * first palette colours met, i.e. those of the top rows. Here the top quarter holds 16 narrow bars of unrelated
 * colours and the rest a smooth ramp of muted colours of more than 12 distinct colours; the ramp must keep its colours.
 * The colour assertion comes before every sentinel so a reverted picker fails on the colours. */
#define KG32M_H 32
#define KG32M_TOP 8
#define KG32M_ERR 25

static void kg32m_rgb(int x, unsigned char *c)
{
    /* three phase-shifted waves: muted mid-tones, far from the 16 ANSI colours, every column its own colour */
    static const unsigned char r[3] = {0, 85, 170};
    int i;

    for (i = 0; i < 3; i++) {
        int ph = (x * 3 + r[i]) % 256, v = ph < 128 ? ph : 255 - ph;      /* triangle 0..127 */

        c[i] = (unsigned char)(40 + v * 3 / 2);
    }
}

static void test_kg32_a_many_colour_picture_with_few_colours_on_top_keeps_its_lower_colours(void)
{
    static unsigned char raw[KG32_W * KG32M_H * 3];
    static const unsigned char top[16][3] = {
        {255, 128, 0}, {128, 255, 0}, {0, 255, 128}, {0, 128, 255}, {128, 0, 255}, {255, 0, 128}, {90, 40, 20}, {20, 90, 40},
        {40, 20, 90}, {200, 200, 100}, {100, 200, 200}, {200, 100, 200}, {240, 240, 240}, {60, 60, 60}, {160, 80, 80}, {80, 160, 80}};
    int x, y, c;
    long sum = 0;
    int err;

    for (y = 0; y < KG32M_H; y++)
        for (x = 0; x < KG32_W; x++) {
            if (y < KG32M_TOP)
                memcpy(raw + (y * KG32_W + x) * 3, top[x / 8], 3);
            else
                kg32m_rgb(x, raw + (y * KG32_W + x) * 3);
        }
    xterm_begin_on(5, 0);
    obtainBudget = 12;
    memset(chunkyFb, 0, sizeof(chunkyFb));
    vtPicPicks = 0;
    vt_put("\x1b[H");
    kg32_send_rgb(1, raw, KG32M_H);
    for (y = KG32M_TOP; y < KG32M_H; y++)
        for (x = 0; x < KG32_W; x++) {
            unsigned long rgb = kg32_pen_rgb(chunkyFb[(TERM_PY(0) + y) * FB_W + TERM_PX(0) + x]);
            unsigned char want[3];

            kg32m_rgb(x, want);
            for (c = 0; c < 3; c++) {
                int e = (int)((rgb >> (16 - 8 * c)) & 255) - want[c];
                sum += e < 0 ? -e : e;
            }
        }
    err = (int)(sum / ((long)(KG32M_H - KG32M_TOP) * KG32_W * 3));
    printf("kg32m: lower region mean error %d of 255 (bound %d), pens held %d\n", err, KG32M_ERR, obtainHeld);
    assert(err <= KG32M_ERR);
    assert(vtPicPens && vtPicPicks == 1);       /* the shared picker ran for it */
    assert(obtainHeld <= 12 + vtTcN);
    tc_end();
}

/* The same on a SIXEL picture (own palette registers, no RGB copy): 36 rows in 6 bands of 6. The top two bands hold
 * 16 registers in 8-pixel stripes, the lower four a muted ramp with every column its own register (128 registers,
 * far more than the 12 free pens). Handing the registers out first-come left the ramp on the nearest ANSI pens; the
 * shared picker (VtSixNeedsPicker, VtPicMake indexed) gives the 12 pens to the registers covering most of the
 * picture and dithers every register onto {ANSI + those pens}. The colour assertion comes before the sentinels, so
 * a reverted mapping fails on colour. */
#define SXL_TOP 12                      /* two 6-row bands of the 16 top colours */
#define SXL_H (SXL_TOP + 24)            /* then four 6-row bands of the ramp */
#define SXL_ERR 25
static void sxl_want(int x, unsigned char *c)
{
    unsigned char raw[3];
    int i;

    kg32m_rgb(x, raw);
    for (i = 0; i < 3; i++)
        c[i] = (unsigned char)(((raw[i] * 100 / 255) * 255 + 50) / 100);   /* what the engine makes of 0-100 percent */
}

/* append a sixel run: x blank columns, then w columns of all six bits, register reg */
static int sxl_run(char *o, int reg, int x, int w)
{
    int n = sprintf(o, "#%d", reg);

    if (x > 0)
        n += sprintf(o + n, "!%d?", x);
    return n + sprintf(o + n, "!%d~$", w);
}

static void test_sixel_32_a_many_register_picture_with_few_colours_on_top_keeps_its_lower_colours(void)
{
    static const unsigned char top[16][3] = {
        {255, 128, 0}, {128, 255, 0}, {0, 255, 128}, {0, 128, 255}, {128, 0, 255}, {255, 0, 128}, {90, 40, 20}, {20, 90, 40},
        {40, 20, 90}, {200, 200, 100}, {100, 200, 200}, {200, 100, 200}, {240, 240, 240}, {60, 60, 60}, {160, 80, 80}, {80, 160, 80}};
    static char sx[24000];
    int x, y, c, n, b, err;
    long sum = 0;

    n = sprintf(sx, "\033P9q");      /* P1 9: 1:1 aspect, one sixel row is one pixel row (the default 2:1 doubles) */
    for (x = 0; x < 16; x++)
        n += sprintf(sx + n, "#%d;2;%d;%d;%d", x + 1, top[x][0] * 100 / 255, top[x][1] * 100 / 255, top[x][2] * 100 / 255);
    for (x = 0; x < KG32_W; x++) {
        unsigned char raw[3];

        kg32m_rgb(x, raw);
        n += sprintf(sx + n, "#%d;2;%d;%d;%d", 17 + x, raw[0] * 100 / 255, raw[1] * 100 / 255, raw[2] * 100 / 255);
    }
    for (b = 0; b < 2; b++) {
        for (x = 0; x < 16; x++)
            n += sxl_run(sx + n, x + 1, x * 8, 8);
        n += sprintf(sx + n, "-");
    }
    for (b = 0; b < 4; b++) {
        for (x = 0; x < KG32_W; x++)
            n += sxl_run(sx + n, 17 + x, x, 1);
        n += sprintf(sx + n, b < 3 ? "-" : "");
    }
    n += sprintf(sx + n, "\033\\");
    assert(n < (int)sizeof(sx));
    xterm_begin_on(5, 0);
    obtainBudget = 12;
    memset(chunkyFb, 0, sizeof(chunkyFb));
    vtPicPicks = 0;
    vt_put("\x1b[H");
    VtWrite((const UBYTE *)sx, (long)n);
    for (y = SXL_TOP; y < SXL_H; y++)
        for (x = 0; x < KG32_W; x++) {
            unsigned long rgb = kg32_pen_rgb(chunkyFb[(TERM_PY(0) + y) * FB_W + TERM_PX(0) + x]);
            unsigned char want[3];

            sxl_want(x, want);
            for (c = 0; c < 3; c++) {
                int e = (int)((rgb >> (16 - 8 * c)) & 255) - want[c];
                sum += e < 0 ? -e : e;
            }
        }
    err = (int)(sum / ((long)(SXL_H - SXL_TOP) * KG32_W * 3));
    printf("sixel32: lower region mean error %d of 255 (bound %d), pens held %d\n", err, SXL_ERR, obtainHeld);
    assert(err <= SXL_ERR);
    assert(vtPicPens && vtPicPicks == 1);       /* the shared picker ran for it */
    assert(obtainHeld <= 12 + vtTcN);
    tc_end();
    assert(obtainHeld == 0 && vecLive == 0);    /* the picture's pens go back with the screen */
}

/* KG-10: VtOpen hands the engine the screen mode's Resolution as the pixel
 * aspect (PAL hires 22:44 style), and square when the mode is unknown; a
 * display reopen on another mode updates it. */
static void test_kg10_the_screens_pixel_aspect_reaches_the_engine(void)
{
    modeRx = 22; modeRy = 44;
    aspectCalls = 0;
    xterm_begin();
    assert(aspectCalls >= 1 && aspectRx == 22 && aspectRy == 44);
    /* reopen on a square-pixel mode: the surviving engine is told again */
    modeRx = 44; modeRy = 44;
    aspectCalls = 0;
    xterm_begin();
    assert(aspectCalls >= 1 && aspectRx == 44 && aspectRy == 44);
    /* unknown mode: square (0) */
    modeRx = 0;
    aspectCalls = 0;
    xterm_begin();
    assert(aspectCalls >= 1 && aspectRx == 0 && aspectRy == 0);
}

/* RIP-H2: a RIP canvas (vtengine image kind 4, z = -1, its own palette, index 0
 * opaque) reaches the screen through VtWrite and VtDrawImages like a sixel:
 * the filled bar gets the pen of its palette colour, and canvas index 0 around
 * it is painted in the default background pen, not left as the text cell. */
static void test_rip_h2_a_rip_canvas_through_vtwrite_is_drawn_with_index_0_opaque(void)
{
    vt_image_view v;
    unsigned long runs0;
    UBYTE barpen, bgpen;

    xterm_begin();
    vt_put("\033c\033[2J");                 /* no picture left from the tests before */
    assert(vt_images(vtTerm) == 0);
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    chunkyCalls = 0;
    vtImgRuns = 0;
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();                           /* the preference, not the engine call, turns RIP on */
    vt_put("\033[2!\r\n");                  /* a RIP line starts a line */
    /* fill style solid, colour 9; bar (10,10)-(100,100) */
    vt_put("!|S0109|B0A0A2S2S\r\n");
    assert(vt_images(vtTerm) == 1);
    runs0 = vtImgRuns;
    assert(runs0 > 0 && chunkyCalls > 0);       /* VtDrawImages ran for the canvas */
    assert(vt_row_image(vtTerm, 0, 0, &v) == 1);
    assert(v.kitty == 0 && v.z < 0 && v.w == 640 && v.h == 350);
    assert(v.pal[9] != 0 && v.pix[50 * 640 + 50] == 9 && v.pix[200 * 640 + 150] == 0);
    barpen = term_pen_map[9];                       /* RIP-COLOUR: index i is pen i, holding the RIP colour */
    assert(fakePen[barpen] == (v.pal[9] & 0xFFFFFFUL));
    bgpen = term_pen_map[VtPenFor(VT_COLOR_DEFAULT_BG)];
    assert(chunkyFb[(TERM_PY(0) + 50) * FB_W + TERM_PX(0) + 50] == barpen);     /* inside the bar */
    assert(chunkyFb[(TERM_PY(0) + 200) * FB_W + TERM_PX(0) + 150] == bgpen);    /* index 0: painted, not skipped */
    /* a later change redraws through the same path (the canvas serial moved) */
    vtImgRuns = 0;
    vt_put("!|S0101|B0A0A2S2S\r\n");
    assert(vtImgRuns > 0);
    /* H2c: with timing on, a full redraw sums one clock delta per blit and
     * nothing for the text; off, the sum stays put */
    vtImgRuns = 0;
    vtImgBlitCounts = 0;
    vtImgTime = TRUE;
    VtDraw(NULL, 0, 0, term_cols, term_rows);
    vtImgTime = FALSE;
    assert(vtImgRuns > 0 && vtImgBlitCounts == 7 * vtImgRuns);
    VtDraw(NULL, 0, 0, term_cols, term_rows);
    assert(vtImgBlitCounts == 7 * (vtImgRuns / 2));
    /* A500 size: 9 s per redraw over 10 redraws on the PAL E-clock. The old
     * (counts / n) * 1000 wrapped past 2^32 here and printed a small number. */
    assert(VtEClockUs(709379UL * 90, 10, 709379UL) == 9000000UL);
    assert(VtEClockUs(709379UL, 1, 709379UL) == 1000000UL);
    assert(VtEClockUs(354689UL, 1, 709379UL) == 499999UL);
    assert(VtEClockUs(5, 0, 709379UL) == 0 && VtEClockUs(5, 1, 0) == 0);
}

/* RIP-COLOUR: RIP colour i is exactly the EGA colour whatever the user's ANSI palette is. The screen's pens
 * take the RIP palette and index i draws with pen i (SyncTERM does the same). With a reversed ANSI palette the
 * nearest-pen match put 0x0D on a pen that is not 0xFF55FF. vtRipPensLoads is the sentinel that the load ran. */
static void test_rip_colour_index_is_the_exact_ega_colour_with_a_custom_ansi_palette(void)
{
    UWORD saved[16];
    int i, pen13, pen1;
    unsigned long loads;

    xterm_begin();
    vt_put("\033c\033[2J");
    memcpy(saved, prefs.AnsiColors, sizeof saved);
    for (i = 0; i < 16; i++)
        prefs.AnsiColors[i] = saved[15 - i];    /* a user palette: nothing where the default has it */
    memset(fakePen, 0, sizeof fakePen);
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    loads = vtRipPensLoads;
    vtImgSerial = -1;
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();
    vt_put("\033[2!\r\n");
    vt_put("!|S010D|B0A0A2S2S|S0101|B5K0A8C2S\r\n");   /* colour 0D: (10,10)-(100,100); colour 01: (200,10)-(300,100) */
    assert(vtRipPensLoads > loads);
    pen13 = chunkyFb[(TERM_PY(0) + 50) * FB_W + TERM_PX(0) + 50];
    pen1 = chunkyFb[(TERM_PY(0) + 50) * FB_W + TERM_PX(0) + 250];
    assert(pen13 == term_pen_map[13] && pen1 == term_pen_map[1]);
    assert(fakePen[pen13] == 0xFF55FFUL);
    assert(fakePen[pen1] == 0x0000AAUL);
    memcpy(prefs.AnsiColors, saved, sizeof saved);
}

/* RIP-SLOW: one write of many commands is one flush, not one per command (vtRipFlushes is the sentinel); a
 * buffer that takes longer than the cap still flushes on the way. */
static void test_rip_a_write_of_many_commands_flushes_once(void)
{
    static char buf[2048];
    int i, n = 0, before;
    unsigned long f0;

    xterm_begin();
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();
    vt_put("\033[2!\r\n");
    n += sprintf(buf + n, "!|S0109");
    for (i = 0; i < 40; i++)
        n += sprintf(buf + n, "|B%02d%02d%02d%02d", i % 30, i % 30, i % 30 + 5, i % 30 + 5);
    n += sprintf(buf + n, "\r\n");
    f0 = vtRipFlushes;
    before = flushes;
    VtWrite((const UBYTE *)buf, n);
    assert(vt_rip_commands(vtTerm) >= 40);
    assert(vtRipFlushes - f0 == 1);                 /* was 41: one per command */
    assert(flushes - before <= 2);
    /* the time cap: a clock that jumps 150 ms per command flushes more than once, but not per command */
    {
        static struct Device timer;
        extern struct Device *TimerBase;

        TimerBase = &timer;
        f0 = vtRipFlushes;
        eclockStep = 709379UL * 150 / 1000;
        VtWrite((const UBYTE *)buf, n);
        eclockStep = 7;
        TimerBase = NULL;
        assert(vtRipFlushes - f0 > 2);
    }
}

/* RIP-SLOW-2: a RIP canvas fitted to a 1:2 pixel-aspect screen (the scaled path of VtImgRun) is blitted in few
 * VtImgWrite runs, one per cell row, not one per output pixel row. The frame hash pins the output pixels. */
static unsigned long fbHash(void)
{
    unsigned long h = 2166136261UL;
    int i;

    for (i = 0; i < FB_W * FB_H; i++)
        h = (h ^ chunkyFb[i]) * 16777619UL;
    return h;
}

#define RIPSLOW2_HASH 12495468438034373417UL
#define RIPSLOW2_MAXRUNS 40
static void test_rip_slow_2_a_scaled_canvas_is_blitted_in_batches(void)
{
    static char buf[40000];
    int i, n = 0;
    unsigned long runs0;
    int calls0;

    modeRx = 22; modeRy = 44;
    xterm_begin();
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();
    vt_put("\033[2!\r\n");
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    n += sprintf(buf + n, "!|S0109|B00000S2S");        /* the whole canvas: every row dirty */
    for (i = 0; i < 1500; i++)
        n += sprintf(buf + n, "|S01%c%c|B%02d%02d%02d%02d", "0123456789ABCDEF"[i % 16] == '0' ? '1' : "0123456789ABCDEF"[i % 16],
                     '0', (i * 7) % 60, (i * 3) % 30, (i * 7) % 60 + 9, (i * 3) % 30 + 9);
    n += sprintf(buf + n, "\r\n");
    chunkyCalls = 0;
    runs0 = vtImgRuns;
    calls0 = chunkyCalls;
    VtWrite((const UBYTE *)buf, n);
    {
        vt_image_view v;
        assert(vt_row_image(vtTerm, 0, 0, &v) == 1);
        assert(v.dh > 0 && v.dh != v.h);               /* the scaled path is the one under test */
        if (getenv("RIPSLOW_PRINT"))
            fprintf(stderr, "dh=%d runs=%lu chunky=%d hash=%lu\n", (int)v.dh, vtImgRuns - runs0, chunkyCalls - calls0, fbHash());
    }
    assert(fbHash() == RIPSLOW2_HASH);
    assert(vtImgRuns - runs0 <= RIPSLOW2_MAXRUNS);      /* was 248: one run per output pixel row */
    modeRx = 0; modeRy = 0;
    xterm_begin();
}

/* RIP palette entry 0 is a real colour: set non-black, the canvas pixels of
 * index 0 draw with that colour's pen, not the default background pen (only a
 * sixel's index 0 means unset). */
static void test_rip_index_0_is_the_palette_colour_not_the_background(void)
{
    vt_image_view v;
    UBYTE pen0;

    xterm_begin();
    vt_put("\033c\033[2J");
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();
    vt_put("\033[2!\r\n");
    vt_put("!|a0004|S0109|B0A0A2S2S\r\n");   /* entry 0 -> EGA colour 4; a bar of colour 9 */
    assert(vt_row_image(vtTerm, 0, 0, &v) == 1);
    assert(v.kitty == 0 && v.bg0 == 0 && v.pix[200 * 640 + 150] == 0);
    assert((v.pal[0] & 0xFFFFFFUL) != 0);
    pen0 = term_pen_map[0];                         /* RIP-COLOUR: pen 0 holds the RIP colour 0 (0xAA0000) */
    assert(fakePen[pen0] == 0xAA0000UL);
    assert(chunkyFb[(TERM_PY(0) + 200) * FB_W + TERM_PX(0) + 150] == pen0);
}

/* RIP-ICONS: a 1I icon reaches the canvas through the bytes path DCTelnet
 * --replay takes (the fixture file in 1 KB chunks into VtWrite, as ReplayFeed
 * through ShowText), read from <Download Path>/<board>/ by the reader VtOpen
 * sets. vt_rip_icons is the sentinel that the reader's bytes were drawn. The
 * icon is vtcon's test_rip 8x2 file: header width-1, height-1, then planes. */
static void test_rip_icons_a_1i_icon_is_read_from_the_board_folder(void)
{
    static const unsigned char icn[] = { 7, 0, 1, 0, 0xF0, 0x0F, 0xAA, 0x00, 0xFF, 0xFF, 0xFF, 0xFF };
    char dir[64] = "/tmp/dctelnet-ripicons-XXXXXX", path[160], cmd[128];
    unsigned char chunk[1024];
    vt_image_view v;
    FILE *f;
    size_t n;

    assert(mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/bbs.example", dir);
    assert(mkdir(path, 0755) == 0);
    snprintf(path, sizeof(path), "%s/bbs.example/TEST.ICN", dir);
    f = fopen(path, "wb");
    assert(f && fwrite(icn, 1, sizeof(icn), f) == sizeof(icn));
    fclose(f);
    xterm_begin();                                  /* resets prefs: the Download Path comes after */
    strcpy((char *)prefs.DownloadPath, dir);
    vt_put("\033c\033[2J");
    VtSetDownloadHost("bbs.example");
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();
    vt_put("\033[2!\r\n");
    assert(vt_rip_icons(vtTerm) == 0);
    f = fopen("fixtures/rip-icon.rip", "rb");
    assert(f);
    while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0)
        VtWrite(chunk, (long)n);
    fclose(f);
    assert(vt_rip_icons(vtTerm) == 1);              /* the reader ran and the icon was drawn */
    assert(vt_row_image(vtTerm, 0, 0, &v) == 1);
    assert(v.pix[3 * 640 + 4] == 5 && v.pix[4 * 640 + 4] == 15 && v.pix[3 * 640 + 12] == 0);

    /* Another board has no such file and PROGDIR:Icons/ has none: no icon. */
    VtSetDownloadHost("other.example");
    vt_put("\033c\033[2J\033[2!\r\n");
    vt_put("!|1I0403001" "0000TEST\r\n");
    assert(vt_rip_icons(vtTerm) == 1);

    VtSetDownloadHost(NULL);
    prefs.DownloadPath[0] = 0;
    snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
    assert(system(cmd) == 0);
}

/* RIP-H3: the per-site RIPscrip preference reaches the engine. The test drives
 * VtApplyRip (open, menu and site change all call it) and the byte path VtWrite:
 * Off leaves the RIP line as text (no canvas, no parsed command); Auto and On
 * draw it; Off again drops the canvas. vt_rip_commands is the sentinel that the
 * adapter ran. */
static const char ripLine[] = "!|S0109|B0A0A2S2S\r\n";

static void rip_h3_feed_with(UBYTE mode, int *images, long *cmds)
{
    xterm_begin();
    vt_put("\033c\033[2J\r\n");
    assert(vt_images(vtTerm) == 0);
    prefs.RipMode = mode;
    VtApplyRip();
    vt_put(ripLine);
    *images = vt_images(vtTerm);
    *cmds = vt_rip_commands(vtTerm);
}

static void test_rip_h3_the_ripscrip_preference_reaches_the_engine(void)
{
    int images, n;
    long cmds;
    const vt_cell *row;

    rip_h3_feed_with(RIPMODE_OFF, &images, &cmds);
    assert(images == 0 && cmds == 0);
    row = vt_row(vtTerm, 1, &n);
    assert(n >= 3 && row[0].ch == '!' && row[1].ch == '|' && row[2].ch == 'S');   /* kept as text */

    rip_h3_feed_with(RIPMODE_ON, &images, &cmds);
    assert(images == 1 && cmds >= 2);

    rip_h3_feed_with(RIPMODE_AUTO, &images, &cmds);     /* the default; the engine treats a valid line as RIP */
    assert(images == 1 && cmds >= 2);

    /* Auto stays text until the host speaks RIP; On is active at once */
    xterm_begin();
    vt_put("\033c\033[2J\r\n");
    prefs.RipMode = RIPMODE_OFF;                        /* a fresh adapter: On -> Auto keeps the engine active */
    VtApplyRip();
    prefs.RipMode = RIPMODE_AUTO;
    VtApplyRip();
    assert(vt_rip_active(vtTerm) == 0);
    vt_put("plain text\r\n");
    assert(vt_rip_active(vtTerm) == 0 && vt_images(vtTerm) == 0);
    vt_put("\033[!");
    assert(vt_rip_active(vtTerm) == 1);
    vt_put(ripLine);
    assert(vt_images(vtTerm) == 1);
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();
    assert(vt_rip_active(vtTerm) == 1);
    xterm_begin();
    vt_put("\033c\033[2J\r\n");
    prefs.RipMode = RIPMODE_OFF;
    VtApplyRip();
    prefs.RipMode = RIPMODE_AUTO;
    VtApplyRip();
    vt_put(ripLine);                                    /* a valid !| line also starts Auto */
    assert(vt_rip_active(vtTerm) == 1 && vt_images(vtTerm) == 1);

    prefs.RipMode = RIPMODE_OFF;                        /* changed while connected */
    VtApplyRip();
    assert(vt_rip_commands(vtTerm) == 0);               /* the adapter is gone: the next RIP line stays text */
    images = vt_images(vtTerm);
    assert(images == 0);                                /* and the picture with it, not only the parsing */
    vt_put(ripLine);
    assert(vt_images(vtTerm) == images);
}

/* RIP bulletin bugs (rip-bull-bugs): a BBS bulletin sends many RIP commands in a row. */

/* 1. Flicker: a RIP command repaints what it changed (vt_rip_take_dirty), not the whole canvas, and the text
 * cells under the opaque canvas are not blanked. A small bar after a full canvas blits a few rows only. */
static void test_rip_bull_1_a_small_command_blits_only_its_dirty_rows(void)
{
    unsigned long full, small;
    UBYTE barpen;
    vt_image_view v;

    xterm_begin();
    calls[0] = 0;
    vt_put("\033c\033[2J");
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    prefs.RipMode = RIPMODE_ON;
    calls[0] = 0;
    VtApplyRip();
    calls[0] = 0;
    vt_put("\033[2!\r\n");
    calls[0] = 0;
    vt_put("!|S0109|B0A0A2S2S\r\n");
    vtImgRuns = 0;
    VtDraw(NULL, 0, 0, term_cols, term_rows);
    full = vtImgRuns;
    assert(full > 10);                                          /* the whole 350-row canvas */

    vtImgRuns = 0;
    calls[0] = 0;
    vt_put("!|S0101|B0A0A141E\r\n");                            /* bar (10,10)-(40,50): 40 rows */
    small = vtImgRuns;
    assert(small > 0 && small * 3 < full);                      /* the sentinel: blitted, and not all of it */
    assert(vt_row_image(vtTerm, 0, 0, &v) == 1);
    barpen = term_pen_map[1];                       /* RIP-COLOUR: index i is pen i */
    assert(chunkyFb[(TERM_PY(0) + 20) * FB_W + TERM_PX(0) + 20] == barpen);     /* the new bar is on screen */
    VtClose();
}

/* 2. #87 colour picker: a picture's pens are keyed on the palette, not the image serial, so a RIP canvas whose
 * palette stays put is picked once, not once a command. */
static void rip_bull_bar(int colour, int x0)
{
    static const char dig[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    char cmd[64];

    sprintf(cmd, "!|S01%c%c|B%c%c0A%c%c1E\r\n", dig[colour / 36], dig[colour % 36],
            dig[x0 / 36], dig[x0 % 36], dig[(x0 + 20) / 36], dig[(x0 + 20) % 36]);
    calls[0] = 0;
    vt_put(cmd);
}

/* RIP-COLOUR: the RIP palette is loaded onto the screen's pens once per palette, not once per command. */
static void test_rip_bull_2_the_canvas_pens_are_picked_once_per_palette(void)
{
    unsigned long picks;
    int i;

    xterm_begin_on(5, 0);
    obtainBudget = 12;
    calls[0] = 0;
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_ON;
    calls[0] = 0;
    VtApplyRip();
    calls[0] = 0;
    vt_put("\033[2!\r\n");
    vtRipPensLoads = 0;
    for (i = 1; i <= 15; i++)                                   /* 15 colours */
        rip_bull_bar(i, 10 + 30 * (i - 1));
    picks = vtRipPensLoads;
    assert(picks >= 1);                                         /* the sentinel: the RIP palette went onto the pens */
    for (i = 0; i < 3; i++)
        rip_bull_bar(15, 10 + 30 * 14);                         /* more commands, the same palette */
    assert(vtRipPensLoads == picks);                                /* not loaded again */
    calls[0] = 0;
    vt_put("!|a0904\r\n");                                      /* palette entry 9 changes */
    assert(vtRipPensLoads == picks + 1);                            /* a new palette: loaded again */
    vt_put("!|Q3F3E3D3C3B3A39383736353433323130\r\n");          /* mid-stream |Q: all 16 entries change */
    assert(vtRipPensLoads == picks + 2);                            /* |Q reloads the pens too */
    VtClose();
}

/* 5. B90-HALF: bull90 sets a RIP text window on rows 13-24; the board's RIP_RESET_WINDOWS
 *    after the pause (auto mode) gives the whole screen back, also when a clear comes first. */
static void rip_bull_5_feed_bull90(void)
{
    static const char *const lines[] = {
        "\033[2J\033[HGraphics test: RIPscrip\r\n",
        "!|*|E|Q0001020304050K071K1L1M1N1O1P1Q1R\r\n",
        "!|S0101|B000K0Z2S\r\n",
        "!|w000D270O10\r\n",
        "!|a0104\r\n",
        "!|#\r\n",
        "End of RIPscrip test.\r\n",
        NULL
    };
    int i, cx, cy;

    for (i = 0; lines[i]; i++) {
        calls[0] = 0;
        vt_put(lines[i]);
    }
    calls[0] = 0;
    vt_put("\033[H");
    vt_cursor(vtTerm, &cx, &cy);
    assert(cy == 13);                                           /* the bulletin's text window holds */
}

static void test_rip_bull_5_a_text_window_ends_with_the_rip_screen(void)
{
    int pass, cx, cy;

    for (pass = 0; pass < 3; pass++) {
        xterm_begin();
        calls[0] = 0;
        vt_put("\033c\033[2J");
        prefs.RipMode = RIPMODE_AUTO;
        calls[0] = 0;
        VtApplyRip();
        rip_bull_5_feed_bull90();
        calls[0] = 0;
        vt_put("(Pause)...Space To Resume: \r\033[K");
        if (pass == 1) {
            calls[0] = 0;
            vt_put("\033[2J");                                  /* a clear before the reset */
        }
        calls[0] = 0;
        if (pass == 2)
            vt_put("\033[2J\033[HWhich Bulletin? \r\n");    /* auto leaves RIP: no RIP command follows */
        else
            vt_put("\r\n!|*\r\n");
        if (pass == 2)
            assert(vt_rip_active(vtTerm) == 0);                 /* the sentinel: the auto exit ran */
        calls[0] = 0;
        vt_put("\033[H");
        vt_cursor(vtTerm, &cx, &cy);
        assert(cy == 0);                                        /* the whole screen is back */
        VtClose();
    }
}

/* 6. The screen a door or menu draws after its clear gets all rows. bull90 sets a RIP text window (|w, rows
 * 13..24: scroll region and origin mode). The bulletins door then redraws in ONE write: SGR, ESC[2J ESC[H,
 * its logo, with no RIP_RESET_WINDOWS. The auto exit used to run at the end of that write, after the logo
 * had been laid out inside the window: the owner's half-height screen. It now runs at the clear. Also
 * with the clear split between two writes. */
static void test_rip_bull_6_the_screen_after_the_clear_gets_all_rows(void)
{
    int pass, cx, cy;
    unsigned long leaves;

    for (pass = 0; pass < 2; pass++) {
        xterm_begin();
        calls[0] = 0;
        vt_put("\033c\033[2J");
        prefs.RipMode = RIPMODE_AUTO;
        calls[0] = 0;
        VtApplyRip();
        rip_bull_5_feed_bull90();
        calls[0] = 0;
        vt_put("Which Bulletin (?)=List, (Enter)=none? ");
        assert(vt_rip_active(vtTerm) == 1);
        leaves = vtRipClsLeaves;
        calls[0] = 0;
        if (pass == 0)
            vt_put("\033[0m\033[37;40m\033[2J\033[HUptown Bulletins");
        else {
            vt_put("\033[0m\033[37;40m\033[2");
            calls[0] = 0;
            vt_put("J\033[HUptown Bulletins");
        }
        assert(vtRipClsLeaves == leaves + 1);                   /* the sentinel: the leave at the clear ran */
        assert(vt_rip_active(vtTerm) == 0);
        vt_cursor(vtTerm, &cx, &cy);
        if (cy != 0 || cx != 16) {
            printf("FAIL bull_6 pass %d: the logo after the clear ended at row %d col %d, want row 0 col 16\n",
                   pass, cy, cx);
            assert(0);
        }
        /* a clear that RIP follows in the same write keeps RIP */
        calls[0] = 0;
        rip_bull_5_feed_bull90();
        assert(vt_rip_active(vtTerm) == 1);
        leaves = vtRipClsLeaves;
        calls[0] = 0;
        vt_put("\033[2J\033[H\r\n!|*|c0F\r\n");                 /* RIP starts a line, as the engine wants */
        assert(vtRipClsLeaves == leaves);
        assert(vt_rip_active(vtTerm) == 1);
        VtClose();
    }
}

/* 3. Menu RIPscrip Off puts the text screen back at once, not with the next byte from the BBS. */
static void test_rip_bull_3_menu_rip_off_leaves_rip_without_a_byte(void)
{
    xterm_begin();
    calls[0] = 0;
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_ON;
    calls[0] = 0;
    VtApplyRip();
    assert(vt_rip_active(vtTerm) == 1);
    ripReopens = 0;
    prefs.RipMode = RIPMODE_OFF;
    calls[0] = 0;
    VtApplyRip();
    assert(vt_rip_active(vtTerm) == 0);
    assert(ripReopens >= 1);                                    /* the screen switch back ran, no byte needed */
    VtClose();
}

/* 4. Auto: ESC[2J with no RIP command after it leaves RIP and returns to text; with a RIP command it stays. */
static void test_rip_bull_4_auto_clear_screen_without_rip_returns_to_text(void)
{
    xterm_begin();
    calls[0] = 0;
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_AUTO;
    calls[0] = 0;
    VtApplyRip();
    calls[0] = 0;
    vt_put("\033[!");
    calls[0] = 0;
    vt_put(ripLine);
    assert(vt_rip_active(vtTerm) == 1);
    ripReopens = 0;
    calls[0] = 0;
    vt_put("\033[2J");                                          /* a RIP BBS clears with RIP |* , not this */
    calls[0] = 0;
    vt_put("Plain menu\r\n");
    assert(vt_rip_active(vtTerm) == 0);
    assert(ripReopens >= 1);
    VtClose();

    xterm_begin();                                              /* the clear split across two writes */
    calls[0] = 0;
    vt_put("\033c\033[2J");
    calls[0] = 0;
    VtApplyRip();
    calls[0] = 0;
    vt_put("\033[!");
    calls[0] = 0;
    vt_put(ripLine);
    calls[0] = 0;
    vt_put("\033[2");
    calls[0] = 0;
    vt_put("JText\r\n");
    assert(vt_rip_active(vtTerm) == 0);
    VtClose();

    xterm_begin();                                              /* a RIP command after the clear: stay */
    calls[0] = 0;
    vt_put("\033c\033[2J");
    calls[0] = 0;
    VtApplyRip();
    calls[0] = 0;
    vt_put("\033[!");
    calls[0] = 0;
    vt_put(ripLine);
    calls[0] = 0;
    vt_put("\033[2J");
    calls[0] = 0;
    vt_put(ripLine);
    assert(vt_rip_active(vtTerm) == 1);
    VtClose();

    xterm_begin();                                              /* On never leaves */
    calls[0] = 0;
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_ON;
    calls[0] = 0;
    VtApplyRip();
    calls[0] = 0;
    vt_put("\033[2J");
    calls[0] = 0;
    vt_put("Text\r\n");
    assert(vt_rip_active(vtTerm) == 1);
    prefs.RipMode = RIPMODE_AUTO;
    calls[0] = 0;
    VtApplyRip();
    VtClose();
}

/* The per-site RIPscrip Fonts preference reaches the engine through VtApplyRip:
 * Stroke draws RIP font style 1 with Hershey strokes (the sentinel counts the
 * stroke glyphs), Bitmap with the 8x8 font, and the canvas pixels differ. */
static unsigned long rip_font_canvas_sum(UBYTE fonts, long *strokeGlyphs)
{
    vt_image_view v;
    unsigned long sum = 0;
    long i, g0 = vt_rip_stroke_glyphs();

    xterm_begin();
    vt_put("\033c\033[2J\r\n");
    prefs.RipMode = RIPMODE_OFF;
    VtApplyRip();
    prefs.RipMode = RIPMODE_ON;
    prefs.RipFonts = fonts;
    VtApplyRip();
    vt_put("!|c0F|Y01000200|@2S3CHgRip, a|TZy&\r\n");   /* style 1 (triplex), size 2 */
    assert(vt_row_image(vtTerm, 0, 0, &v) == 1);
    for (i = 0; i < (long)v.w * v.h; i++)
        sum = sum * 31 + v.pix[i];
    *strokeGlyphs = vt_rip_stroke_glyphs() - g0;
    return sum;
}

static void test_rip_fonts_preference_reaches_the_engine(void)
{
    long strokeN, bitmapN;
    unsigned long stroke = rip_font_canvas_sum(RIPFONT_STROKE, &strokeN);
    unsigned long bitmap = rip_font_canvas_sum(RIPFONT_BITMAP, &bitmapN);

    assert(strokeN > 0 && bitmapN == 0);
    assert(stroke != bitmap);
}

/* H4: ESC[! through the data path (VtWrite) on Auto switches to the site's RIP
 * screen once, a plain text session never does, RIP ending (ESC[1!) or the
 * session ending puts the previous screen back. */
static void test_rip_h4_the_screen_switch_is_wired_through_the_data_path(void)
{
    const ULONG siteMode = 0x29000UL, appMode = 0x11000UL;

    xterm_begin();
    vt_put("\033c\033[2J\r\n");
    VtRipEnd();
    prefs.RipMode = RIPMODE_OFF;
    VtApplyRip();
    prefs.RipMode = RIPMODE_AUTO;
    VtApplyRip();
    prefs.DisplayID = appMode;
    prefs.State = (prefs.State & ~APP_RENDERER_ALL) | APP_RENDERER_CONSOLE_DEVICE;
    prefs.RipScreen = RIPSCREEN_MODE;
    prefs.RipDisplayID = siteMode; prefs.RipWidth = 640; prefs.RipHeight = 480;
    ripReopens = 0; ripDefaultAsked = 0;

    vt_put("plain text\r\nmore \033[1m bold\033[0m\r\n");
    assert(ripReopens == 0 && prefs.DisplayID == appMode);

    vt_put("\033[!");
    assert(vt_rip_active(vtTerm) == 1);
    assert(ripReopens == 1);                                /* the sentinel: the hook ran, once */
    assert(ripReopenWas == appMode && ripReopenDisplayID == siteMode);
    assert(ripReopenRenderer == APP_RENDERER_BUILTIN);      /* D4: the built-in renderer */
    assert(prefs.DisplayWidth == 640 && prefs.DisplayHeight == 480);
    assert(ripDefaultAsked == 0);                           /* a chosen mode needs no default */
    vt_put("more RIP\r\n");
    assert(ripReopens == 1);                                /* not again while it stays active */

    vt_put("\033[1!");                                      /* RIP off: the screen as it was */
    assert(vt_rip_active(vtTerm) == 0);
    assert(ripReopens == 2 && prefs.DisplayID == appMode);
    assert((prefs.State & APP_RENDERER_ALL) == APP_RENDERER_CONSOLE_DEVICE);

    prefs.RipScreen = RIPSCREEN_DEFAULT;                    /* no site mode: the default rule decides */
    vt_put("\033[!");
    assert(ripReopens == 3 && ripDefaultAsked == 1 && prefs.DisplayID == 0x91000UL);
    VtRipEnd();                                             /* the session ends */
    assert(ripReopens == 4 && prefs.DisplayID == appMode);
    assert((prefs.State & APP_RENDERER_ALL) == APP_RENDERER_CONSOLE_DEVICE);
    prefs.RipScreen = RIPSCREEN_DEFAULT;
    prefs.State = (prefs.State & ~APP_RENDERER_ALL) | APP_RENDERER_BUILTIN;
}

/* H5 (D22): a plain left click on a RIPscrip mouse field sends the field's command through
 * the reply path (send_data) and is consumed; Shift or a click outside sends nothing, and
 * a button's hotkey sends the same bytes. */
static void test_rip_h5_click_reaches_the_reply_path(void)
{
    const int cx = TERM_PX(0) + 15, cy = TERM_PY(0) + 15;   /* inside the field 10,10 - 40,40 (base 36: 14 is 40) */
    UWORD noShift = 0, shift = IEQUALIFIER_LSHIFT;

    xterm_begin();
    window.Flags = 0;
    vt_put("\033[!");
    assert(vt_rip_active(vtTerm) == 1);
    vt_put("!|c0F\r\n" "!|L00000A0A\r\n" "!|1M000A0A1414" "1000000go^M\r\n");
    assert(vt_rip_mouse_fields(vtTerm) == 1);                   /* the sentinel: the field is defined */
    sentLen = 0; sentCalls = 0;

    assert(VtRipClick((WORD)cx, (WORD)cy, shift) == FALSE);     /* Shift keeps selecting */
    assert(VtRipClick((WORD)(TERM_PX(0) + 300), (WORD)(TERM_PY(0) + 300), noShift) == FALSE);
    assert(sentCalls == 0 && sentLen == 0);

    assert(VtRipClick((WORD)cx, (WORD)cy, noShift) == TRUE);
    assert(sentCalls == 1 && sentLen == 3 && memcmp(sentBuf, "go\r", 3) == 0);

    vt_put("\033[1!");                                          /* RIP off: not RIP's click */
    sentLen = 0; sentCalls = 0;
    assert(VtRipClick((WORD)cx, (WORD)cy, noShift) == FALSE && sentCalls == 0);
    VtClose();
}

/* H5: a RIPscrip button's hotkey (1U, here 1T = 'A') sent as a typed character reaches the
 * reply path with the button's command; any other character sends nothing. */
static void test_rip_h5_hotkey_reaches_the_reply_path(void)
{
    xterm_begin();
    vt_put("\033[!");
    assert(vt_rip_active(vtTerm) == 1);
    vt_put("!|c0F\r\n" "!|1U0K0K28141T00<>Alpha<>alpha^M\r\n");
    assert(vt_rip_mouse_fields(vtTerm) == 1);                   /* the sentinel: the button is defined */
    sentLen = 0; sentCalls = 0;

    assert(VtRipKey('x') == FALSE);
    assert(sentCalls == 0 && sentLen == 0);

    assert(VtRipKey('A') == TRUE);
    assert(sentCalls == 1 && sentLen == 6 && memcmp(sentBuf, "alpha\r", 6) == 0);

    sentLen = 0; sentCalls = 0;
    assert(VtRipKey('a') == TRUE);                              /* case-insensitive */
    assert(sentCalls == 1 && sentLen == 6 && memcmp(sentBuf, "alpha\r", 6) == 0);
    VtClose();
}

/* H7: `DCTelnet --replay <file>` feeds the file as host output (ShowText -> VtWrite) and prints
 * VtCanvasSum() and vtImgRuns. The fixture is vtcon's tests/test_rip.c stroke_fixture(1, 0, 1)
 * with the stroke option as the default prefs have it (RipFonts: stroke); its sum is vtcon's
 * stroke_gold[0][0][0]. */
static void test_rip_h7_replay_checksum_equals_the_vtcon_golden(void)
{
    static UBYTE buf[512];
    FILE *f = fopen("fixtures/rip-bitmap-text.rip", "rb");
    size_t n, off;

    assert(f);
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    assert(n > 0 && n < sizeof buf);

    xterm_begin();
    prefs.RipMode = RIPMODE_AUTO;
    VtApplyRip();
    vtImgRuns = 0;
    assert(VtCanvasSum() == 0);                                 /* no canvas before the replay */
    for (off = 0; off < n; off += 7)                            /* odd pieces: the split never matters */
        VtWrite(buf + off, (long)(n - off < 7 ? n - off : 7));
    assert(vt_rip_active(vtTerm) == 1);                         /* detected from the `!|` line alone */
    assert(vt_rip_commands(vtTerm) > 0);                        /* the sentinel: the parser ran */
    assert(prefs.RipFonts == RIPFONT_STROKE);
    assert(VtCanvasSum() == 2193060398UL);                      /* vtcon stroke_gold[0][0][0] */
    assert(vtImgRuns > 0);                                      /* the canvas was blitted */
    VtClose();
}

/* Plan H2c part A: the canvas's long single-colour runs reach the screen as
 * RectFills (the blitter), the mixed spans as chunky blits. The fixture is
 * vtcon's 07-buttons.rip after ESC [ !; the sum is its replayed canvas (the same
 * as before the change), the RectFill count the sentinel that the flat path ran. */
static void test_rip_h2c_a_flat_runs_go_out_as_rectfills_through_vtwrite(void)
{
    static UBYTE buf[512];
    FILE *f = fopen("../src/third_party/vtcon/tests/rip/07-buttons.rip", "rb");
    size_t n;
    vt_image_view v;
    int x, y;

    assert(f);
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    assert(n > 0 && n < sizeof buf);

    xterm_begin();
    vt_put("\033c\033[2J");
    memset(chunkyFb, 0xFF, sizeof(chunkyFb));
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();
    vt_put("\033[!");
    vtImgFills = 0;
    chunkyCalls = 0;
    VtWrite(buf, (long)n);
    assert(vt_rip_commands(vtTerm) > 0);
    assert(VtCanvasSum() == 621586454UL);
    assert(vtImgFills > 0);                         /* the sentinel: flat runs ran */
    assert(strstr(calls, "RectFill("));
    /* RectFills and chunky blits together leave every canvas pixel at its mapped pen */
    assert(vt_row_image(vtTerm, 0, 0, &v) == 1);
    for (y = 0; y < v.h && y < term_rows * 8; y++)      /* the rows the screen shows */
        for (x = 0; x < v.w; x++)
            assert(chunkyFb[(TERM_PY(0) + y) * FB_W + TERM_PX(0) + x] == vtImgMap[v.pix[y * v.w + x]]);
    VtClose();
}

/* Plan H2c: the optimised pen-map / flat-run / mixed-span path against the
 * original per-pixel algorithm, kept here as the reference. */
static int ref_flats(VtImgFlat *fl, int n, const UBYTE *row, LONG w, int k)
{
    LONG a = 0, b;
    int was = n;

    while (a < w) {
        for (b = a + 1; b < w && row[b] == row[a]; b++)
            ;
        if (b - a >= VT_IMG_FLAT_MIN) {
            int m;
            for (m = 0; m < was; m++)
                if (fl[m].y1 == k - 1 && fl[m].x0 == a && fl[m].x1 == b - 1 && fl[m].pen == row[a])
                    break;
            if (m < was) {
                fl[m].y1 = (BYTE)k;
            } else {
                fl[n].x0 = (WORD)a; fl[n].x1 = (WORD)(b - 1);
                fl[n].y0 = fl[n].y1 = (BYTE)k;
                fl[n].pen = row[a];
                n++;
            }
        }
        a = b;
    }
    return n;
}

static int ref_spans(const VtImgFlat *flat, int nflat, int k, LONG w, WORD *sp)
{
    LONG x = 0;
    int i, ns = 0;

    while (x < w) {
        LONG e = x;
        int isFlat = 0;
        for (i = 0; i < nflat; i++)
            if (flat[i].y0 <= k && k <= flat[i].y1 && flat[i].x0 == x) {
                e = flat[i].x1 + 1;
                isFlat = 1;
                break;
            }
        if (isFlat) {
            x = e;
            continue;
        }
        for (e = x; e < w; e++) {
            for (i = 0; i < nflat; i++)
                if (flat[i].y0 <= k && k <= flat[i].y1 && flat[i].x0 == e)
                    break;
            if (i < nflat)
                break;
        }
        sp[2 * ns] = (WORD)x;
        sp[2 * ns + 1] = (WORD)e;
        ns++;
        x = e;
    }
    return ns;
}

/* h rows of w pixels laid out by runs[]: lengths of alternating pens, repeated per row
 * (rowkind 0), or shifted by one pixel on odd rows (rowkind 1) so rectangles do not grow. */
static void h2c_equiv_case(const char *name, LONG w, int h, const int *runs, int nruns, int rowkind, unsigned seed)
{
    static UBYTE src[8 * 1280], mapped[8 * 1280], refbuf[8 * 1280];
    static UBYTE map[256];
    static VtImgFlat f1[8 * (VT_IMG_W / VT_IMG_FLAT_MIN)], f2[8 * (VT_IMG_W / VT_IMG_FLAT_MIN)];
    int n1 = 0, n2 = 0, k, i, r;
    LONG stride = (w + 15) & ~15L;

    (void)name;
    for (i = 0; i < 256; i++)
        map[i] = (UBYTE)(255 - i);
    for (k = 0; k < h; k++) {
        LONG x = 0;
        int pen = (int)(seed & 7);
        for (r = 0; x < w; r++) {
            int len = runs[r % nruns];
            if (rowkind == 1 && (k & 1) && r == 0)
                len++;
            while (len-- > 0 && x < w)
                src[k * stride + x++] = (UBYTE)pen;
            pen = (pen + 1 + (int)(seed >> 3 & 1)) & 7;
        }
    }
    for (k = 0; k < h; k++) {
        VtImgMapRow(map, src + k * stride, mapped + k * stride, (UWORD)w);
        for (i = 0; i < w; i++)
            refbuf[k * stride + i] = map[src[k * stride + i]];
        assert(memcmp(mapped + k * stride, refbuf + k * stride, (size_t)w) == 0);
        n1 = VtImgFlats(f1, n1, mapped + k * stride, w, k);
        n2 = ref_flats(f2, n2, refbuf + k * stride, w, k);
    }
    assert(n1 == n2);
    assert(memcmp(f1, f2, (size_t)n1 * sizeof f1[0]) == 0);
    for (k = 0; k < h; k++) {
        WORD s1[2 * VT_IMG_SPANS_MAX], s2[2 * VT_IMG_SPANS_MAX];
        int a = VtImgSpans(f1, n1, k, w, s1), b = ref_spans(f2, n2, k, w, s2);
        assert(a == b);
        assert(memcmp(s1, s2, (size_t)a * 2 * sizeof s1[0]) == 0);
    }
}

static void test_rip_h2c_spans_new_path_equals_the_old_algorithm(void)
{
    int none[] = {1, 2, 3, 5, 7};
    int one[] = {1280};
    int mn1[] = {VT_IMG_FLAT_MIN - 1};
    int mn[] = {VT_IMG_FLAT_MIN};
    int mixed[] = {3, VT_IMG_FLAT_MIN, 5, VT_IMG_FLAT_MIN + 7, 1, VT_IMG_FLAT_MIN - 1};
    int edge[] = {VT_IMG_FLAT_MIN, 4, VT_IMG_FLAT_MIN};
    int tail[] = {2, VT_IMG_FLAT_MIN};
    LONG ws[] = {1, 8, 31, 32, 33, 64, 100, 640, 1280};
    unsigned i;
    int h;

    for (i = 0; i < sizeof ws / sizeof ws[0]; i++)
        for (h = 1; h <= 8; h += 7) {
            h2c_equiv_case("none", ws[i], h, none, 5, 0, 0);
            h2c_equiv_case("all flat", ws[i], h, one, 1, 0, 1);
            h2c_equiv_case("min-1", ws[i], h, mn1, 1, 0, 2);
            h2c_equiv_case("min", ws[i], h, mn, 1, 0, 3);
            h2c_equiv_case("mixed", ws[i], h, mixed, 6, 0, 4);
            h2c_equiv_case("mixed shifted", ws[i], h, mixed, 6, 1, 9);
            h2c_equiv_case("edges", ws[i], h, edge, 3, 0, 5);
            h2c_equiv_case("tail", ws[i], h, tail, 2, 1, 6);
        }
}

/* Plan H2c part B (RIP-SLOW: now one flush per write, the time cap aside): with RIP active a write of
 * several commands is drawn through the sliced path; with RIP off one write is one draw. */
static void test_rip_h2c_b_each_finished_command_is_flushed_through_vtwrite(void)
{
    static const char pic[] = "!|S0109|B0A0A2S2S\r\n!|S0102|B323264642S\r\n!|c0A\r\n";
    int onFlushes;
    long cmds;

    xterm_begin();
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_ON;
    VtApplyRip();
    vt_put("\033[!");
    parses = flushes = 0;
    cmds = vt_rip_commands(vtTerm);
    VtWrite((const UBYTE *)pic, (long)strlen(pic));
    onFlushes = flushes;
    assert(parses == 0);                            /* the sliced path, not vt_write */
    assert(vt_rip_commands(vtTerm) - cmds >= 3);
    assert(onFlushes == 1);                         /* RIP-SLOW: one flush for the write, not one per command */
    assert(layerLocks == 0);                        /* every flush gave the layers back */
    VtClose();

    xterm_begin();
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_OFF;
    VtApplyRip();
    parses = flushes = 0;
    VtWrite((const UBYTE *)pic, (long)strlen(pic));
    assert(parses == 1 && flushes == 1);            /* RIP off: unchanged, one draw */
    VtClose();
}

/* The reference: the same bytes in Auto through one engine vt_write (the path before
 * part C). Bare `!|` activation, so it differs from the On + ESC[! sum of part A. */
static unsigned long rip_auto_oneshot_sum(void)
{
    static UBYTE buf[512];
    unsigned long sum;
    FILE *f = fopen("../src/third_party/vtcon/tests/rip/07-buttons.rip", "rb");
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    VtRipEnd();                                     /* the caller's RIP switch ends first: VtApplyRip now watches it */
    xterm_begin();
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_AUTO; prefs.RipScreen = RIPSCREEN_FIT;
    VtApplyRip();
    vt_write(vtTerm, buf, (long)n);
    sum = (unsigned long)VtCanvasSum();
    VtClose();
    return sum;
}
/* Plan H2c part C: RIP Auto, and the first chunk holds the `!|` line that turns RIP
 * on. The rest of that chunk is drawn command by command, on the RIP screen: held
 * while the screen reopen runs (VtHeldResume, the main loop's call after it), at
 * once when the screen is kept. The fixture is vtcon's 07-buttons.rip in ONE
 * VtWrite; the sum is its one-shot canvas. vtHeldLen is the sentinel that the hold
 * ran, flushes the per-command drawing. */
static void rip_auto_chunk(BOOL reopen, int *flushesAfter, int *heldAfterWrite)
{
    static UBYTE buf[512];
    FILE *f = fopen("../src/third_party/vtcon/tests/rip/07-buttons.rip", "rb");
    size_t n;

    assert(f);
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    assert(n > 0 && n < sizeof buf);

    xterm_begin();
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_AUTO;
    prefs.RipScreen = RIPSCREEN_FIT;
    VtApplyRip();
    assert(!vt_rip_active(vtTerm));
    ripQueueReopen = reopen;
    ripReopenQueued = FALSE;
    parses = flushes = 0;
    VtWrite(buf, (long)n);
    *heldAfterWrite = (int)vtHeldLen;
    if (reopen) {
        assert(ripReopenQueued);                        /* the screen switch asked for a reopen */
        assert(vtHeldLen > 0);                          /* the rest waits for it */
        assert(vt_rip_commands(vtTerm) < 20);           /* and is not parsed yet */
        VtWrite((const UBYTE *)"", 0);                  /* (empty data while held: no effect) */
        ripReopenQueued = FALSE;                        /* the main loop's reopen finished ... */
        VtHeldResume();                                 /* ... and resumes, as DCTelnet.c does */
    }
    *flushesAfter = flushes;
    ripQueueReopen = FALSE;
    assert(vt_rip_active(vtTerm) == 1);
    assert(vt_rip_commands(vtTerm) > 0);                /* the sentinel: the parser ran */
    assert(vtHeldLen == 0 && vtHeld == NULL);           /* nothing held at the end */
    assert(layerLocks == 0);
    assert((unsigned long)VtCanvasSum() == 2553612577UL);   /* the one-shot Auto canvas */
    {
        int keep = parses;

        assert((unsigned long)VtCanvasSum() == rip_auto_oneshot_sum());   /* measured, not just remembered */
        parses = keep;                                  /* (the reference used vt_write) */
    }
}

static void test_rip_h2c_c_auto_chunk_rest_is_drawn_per_command_after_the_reopen(void)
{
    int fl, held;

    rip_auto_chunk(TRUE, &fl, &held);
    assert(held > 0);
    assert(parses == 0);                                /* sliced path throughout, never vt_write */
    assert(fl >= 1);                                    /* the held rest is drawn (RIP-SLOW: one flush) */
    VtClose();
}

static void test_rip_h2c_c_auto_chunk_rest_is_drawn_at_once_when_no_reopen_is_asked(void)
{
    int fl, held;

    rip_auto_chunk(FALSE, &fl, &held);
    assert(held == 0);                                  /* fed inside the same VtWrite */
    assert(parses == 0);
    assert(fl >= 1);
    VtClose();
}

/* RIP held tail draws only under the layer lock: the rest of an Auto chunk, fed
 * command by command after RIP turned on mid-chunk, goes into the screen bitmap
 * like any other draw, so the LayerInfo is held for it (an Intuition menu opened
 * meanwhile cannot be written over). Both paths: the tail fed inside the same
 * VtWrite, and the one VtHeldResume feeds after the screen reopen. The draw count
 * is the sentinel that the tail drew at all. */
static void held_tail_draws(BOOL reopen)
{
    static UBYTE buf[512];
    FILE *f = fopen("../src/third_party/vtcon/tests/rip/07-buttons.rip", "rb");
    size_t n;

    assert(f);
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    xterm_begin();
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_AUTO;
    prefs.RipScreen = RIPSCREEN_FIT;
    VtApplyRip();
    ripQueueReopen = reopen;
    ripReopenQueued = FALSE;
    drawsUnlocked = bltUnlocked = 0;
    VtWrite(buf, (long)n);
    if (reopen) {
        assert(vtHeldLen > 0);
        ripReopenQueued = FALSE;
        VtHeldResume();
    }
    ripQueueReopen = FALSE;
    assert(vt_rip_commands(vtTerm) > 0 && flushes >= 1);    /* the tail was fed and drawn */
    assert(drawsUnlocked == 0 && bltUnlocked == 0);
    assert(layerLocks == 0);
}

static void test_rip_held_tail_draws_only_under_the_layer_lock(void)
{
    held_tail_draws(FALSE);
    VtClose();
    held_tail_draws(TRUE);
    VtClose();
}

/* Bytes that arrive while the rest is held go behind it; text before the `!|` line
 * is drawn as it always was. */
static void test_rip_h2c_c_text_before_the_bar_line_and_bytes_behind_the_hold(void)
{
    static const char pic[] = "hello\r\nworld\r\n!|S0109|B0A0A2S2S\r\n!|c0A\r\n";
    static const char more[] = "!|B323264642S\r\n";
    const vt_cell *row;
    int nc;

    xterm_begin();
    vt_put("\033c\033[2J");
    prefs.RipMode = RIPMODE_AUTO;
    prefs.RipScreen = RIPSCREEN_FIT;
    VtApplyRip();
    ripQueueReopen = TRUE;
    ripReopenQueued = FALSE;
    VtWrite((const UBYTE *)pic, (long)strlen(pic));
    row = vt_row(vtTerm, 0, &nc);
    assert(row[0].ch == 'h' && row[4].ch == 'o');       /* text before the `!|` line: drawn, unchanged */
    row = vt_row(vtTerm, 1, &nc);
    assert(row[0].ch == 'w');
    assert(vt_rip_active(vtTerm) && vtHeldLen > 0);
    {
        long was = vtHeldLen;

        VtWrite((const UBYTE *)more, (long)strlen(more));       /* arrives while held */
        assert(vtHeldLen == was + (long)strlen(more));
        assert(memcmp(vtHeld + was, more, strlen(more)) == 0);  /* behind it */
    }
    ripReopenQueued = FALSE;
    ripQueueReopen = FALSE;
    VtHeldResume();
    assert(vtHeldLen == 0 && vtHeld == NULL);
    VtClose();
}

/* The RIP switch is temporary for the run: in a quick connect (no entry
 * session) the live prefs are what SavePrefs writes, so what it would save
 * must still be the pre-RIP screen and renderer while RIP is active. */
static void test_rip_h4_the_screen_switch_never_reaches_the_prefs_file(void)
{
    const ULONG siteMode = 0x29000UL, appMode = 0x11000UL;
    static struct PrefsStruct toSave;

    xterm_begin();
    vt_put("\033c\033[2J\r\n");
    VtRipEnd();
    prefs.RipMode = RIPMODE_AUTO;
    VtApplyRip();
    prefs.DisplayID = appMode; prefs.DisplayWidth = 800; prefs.DisplayHeight = 600; prefs.DisplayDepth = 8;
    prefs.State = (prefs.State & ~APP_RENDERER_ALL) | APP_RENDERER_CONSOLE_DEVICE;
    prefs.RipScreen = RIPSCREEN_MODE;
    prefs.RipDisplayID = siteMode; prefs.RipWidth = 640; prefs.RipHeight = 480;
    sessionSettingsId = 0;
    SitePrefs_HandInit(&handChanges, &prefs);
    ripReopens = 0;

    vt_put("\033[!");
    assert(ripReopens == 1 && prefs.DisplayID == siteMode);     /* the sentinel: the switch ran */
    SitePrefs_ForSave(&toSave, &prefs, &prefs, FALSE);          /* SavePrefs, quick connect */
    SitePrefs_HandForSave(&handChanges, &toSave);
    assert(toSave.DisplayID == appMode);
    assert(toSave.DisplayWidth == 800 && toSave.DisplayHeight == 600 && toSave.DisplayDepth == 8);
    assert((toSave.State & APP_RENDERER_ALL) == APP_RENDERER_CONSOLE_DEVICE);

    vt_put("\033[1!");                                          /* RIP off: nothing left to take back */
    assert(prefs.DisplayID == appMode);
    SitePrefs_ForSave(&toSave, &prefs, &prefs, FALSE);
    SitePrefs_HandForSave(&handChanges, &toSave);
    assert(toSave.DisplayID == appMode && memcmp(&toSave, &prefs, sizeof(toSave)) == 0);
    prefs.RipScreen = RIPSCREEN_DEFAULT;
    prefs.State = (prefs.State & ~APP_RENDERER_ALL) | APP_RENDERER_BUILTIN;
}

int main(void)
{
    test_the_terminal_starts_below_the_title_bar_and_matches_the_window_rows();
    test_cursor_on_a_black_cell_is_white_at_16_and_32_colours_without_extra_pens();
    test_a_covered_terminal_draws_only_through_the_rastport();
    test_uncovered_again_it_draws_directly();
    test_an_rtg_bitmap_always_takes_the_rastport();
    test_the_pen_map_colours_the_rastport_path_and_stops_direct_drawing();
    test_an_8_plane_screen_takes_the_rastport();
    test_a_16_pixel_font_gives_40_columns();
    test_vtopen_twice_never_draws_through_the_previous_engine();
    test_a_display_reopen_keeps_the_text_and_draws_it_again();
    test_a_reopen_in_another_display_mode_starts_blank();
    test_a_menu_cannot_open_while_the_terminal_draws_into_the_bitmap();
    test_a_menu_open_over_the_terminal_is_drawn_around();
    test_a_menu_opened_while_an_answer_is_sent_is_drawn_around();
    test_a_menu_opens_while_a_rip_picture_is_parsed();
    test_rip_h2c_a_flat_runs_go_out_as_rectfills_through_vtwrite();
    test_rip_h2c_spans_new_path_equals_the_old_algorithm();
    test_rip_h2c_b_each_finished_command_is_flushed_through_vtwrite();
    test_rip_h2c_c_auto_chunk_rest_is_drawn_per_command_after_the_reopen();
    test_rip_h2c_c_auto_chunk_rest_is_drawn_at_once_when_no_reopen_is_asked();
    test_rip_held_tail_draws_only_under_the_layer_lock();
    test_rip_h2c_c_text_before_the_bar_line_and_bytes_behind_the_hold();
    test_ma1_2_line_art_lands_in_the_grid_and_reaches_the_glyph_writer();
    test_ma1_3_blocks_and_shades_map_to_themselves_never_to_the_fallback();
    test_ma1_1_latin1_byte_reaches_the_glyph_writer_unchanged();
    test_ma1_4_sixteen_colours();
    test_ma1_5_6_7_ice_colours_decide_what_blink_draws_as();
    test_ma1_8_cursor_save_restore_position_and_erase();
    test_ma1_init_strings_draw_nothing_and_leave_the_cursor();
    test_ma1_9_the_sample_art_file_gives_the_known_grid();
    test_font_probe_reaches_the_grid_through_vtwrite();
    test_a_drawn_cell_on_a_covered_terminal_goes_out_as_rectfills();
    test_ma2_5_11_utf8_reaches_the_grid_whole_even_split_across_writes();
    test_ma2_14_stream_switch_to_utf8_through_vtwrite();
    test_ma2_14_split_sequence_held_back_through_vtwrite();
    test_ma2_14_flush_draws_held_byte_split_block_still_whole();
    test_ma2_14_apply_personality_keeps_the_switch();
    test_a_session_end_in_the_same_personality_keeps_the_text();
    test_ma2_6_glyph_map_and_fallback();
    test_ma2_8_256_colour_and_24_bit_give_the_same_pen();
    test_a_4_colour_screen_shows_256_colours_through_the_copper();
    test_ma2_9_rtg_rgb_gets_an_obtained_pen_once_and_releases_it();
    test_ma2_9_planar_4_bit_never_asks_for_a_pen();
    test_ma2_9_a_colour_past_the_cache_falls_back_to_the_16_pen_answer();
    test_ma2_9_a_failed_obtain_falls_back_to_the_16_pen_answer();
    test_ma3_1_2_osc_title_reaches_the_window_as_latin1();
    test_ma3_3_title_is_restored_on_reset_and_session_end();
    test_ma3_2_title_shows_in_screen_bar_on_own_screen();
    test_ma3_4_5_mouse_press_release_bytes_and_selection_fallthrough();
    test_ma3_6_motion_modes_and_the_mouse_move_flag();
    test_any_motion_mode_turns_report_mouse_on_without_a_drag();
    test_modern_tool_bar_hover_keeps_the_mouse_move_flag();
    test_opening_the_terminal_window_sets_report_mouse_once();
    test_ma4_2_long_art_fills_the_engine_scrollback_and_only_when_asked();
    test_a_scrollback_size_change_keeps_the_screen_and_the_newest_lines();
    test_ma4_3_shift_page_up_draws_the_previous_page_and_page_down_returns();
    test_ma4_3_a_scrollback_line_narrower_than_the_grid_is_blank_filled();
    test_ma4_4_the_alt_screen_leaves_the_scrollback_alone();
    test_kg8_a_kitty_picture_through_vtwrite_is_drawn_and_a_query_answered();
    test_kgs_a_scrolling_opaque_picture_is_not_painted_over_its_text_cells();
    test_kgr_a_redraw_beside_a_door_picture_does_not_repaint_it();
    test_kfp_the_door_focus_clicks_leave_its_picture_shown();
    test_kg32_a_picture_on_a_5_plane_screen_with_12_free_pens_keeps_its_colours();
    test_kg32_a_many_colour_picture_with_few_colours_on_top_keeps_its_lower_colours();
    test_sixel_32_a_many_register_picture_with_few_colours_on_top_keeps_its_lower_colours();
    test_kg10_the_screens_pixel_aspect_reaches_the_engine();
    test_rip_h2_a_rip_canvas_through_vtwrite_is_drawn_with_index_0_opaque();
    test_rip_index_0_is_the_palette_colour_not_the_background();
    test_rip_colour_index_is_the_exact_ega_colour_with_a_custom_ansi_palette();
    test_rip_a_write_of_many_commands_flushes_once();
    test_rip_slow_2_a_scaled_canvas_is_blitted_in_batches();
    test_rip_h3_the_ripscrip_preference_reaches_the_engine();
    test_rip_bull_1_a_small_command_blits_only_its_dirty_rows();
    test_rip_bull_2_the_canvas_pens_are_picked_once_per_palette();
    test_rip_bull_5_a_text_window_ends_with_the_rip_screen();
    test_rip_bull_6_the_screen_after_the_clear_gets_all_rows();
    test_rip_bull_3_menu_rip_off_leaves_rip_without_a_byte();
    test_rip_bull_4_auto_clear_screen_without_rip_returns_to_text();
    test_rip_icons_a_1i_icon_is_read_from_the_board_folder();
    test_rip_fonts_preference_reaches_the_engine();
    test_rip_h4_the_screen_switch_is_wired_through_the_data_path();
    test_rip_h5_click_reaches_the_reply_path();
    test_rip_h5_hotkey_reaches_the_reply_path();
    test_rip_h7_replay_checksum_equals_the_vtcon_golden();
    test_rip_h4_the_screen_switch_never_reaches_the_prefs_file();
    test_aga_pens_text_and_picture_on_an_8_plane_screen();
    test_aga_full_colour_map_takes_the_nearest_pen();
    test_aga_5_to_7_planes_get_pens_of_their_own();
    test_aga_7_plane_picture_colour_maps_to_a_pen_and_survives_a_switch();
    test_aga_4_planes_ham_ehb_and_old_graphics_never_ask_for_a_pen();
    printf("term_engine: all assertions passed\n");
    return 0;
}
