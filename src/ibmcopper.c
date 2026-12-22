/* src/ibmcopper.c -- the copper's ANSI colours with ibmcon.device 1.13. Included by
 * DCTelnet.c, after vtbuiltin.c, whose copper state and pen rules it shares.
 *
 * ibmcon draws every cell in the nearest stock pens (IBMCMD_SETPENS). After
 * each write it tells which rows it drew and how far the text scrolled
 * (IBMCMD_GETDAMAGE); those rows are read back (IBMCMD_READTEXT), get their
 * copper colours, and the cells that need another pen are drawn again.
 * Two kinds of cell stay ibmcon's: a blinking one, which it draws every half
 * second, and the one under its cursor, which it inverts and inverts back. */

#define IBMCMD_GETCURSOR 0x7FE1         // ibmcon.device 1.9: io_Actual = row<<16 | column
#define IBMCMD_GETMODES 0x7FE2          // ibmcon.device 1.10: io_Actual = mode word
#define IBMCON_MODE_CURSOR_KEYS 0x08    //   bit 3: cursor key mode (CSI ?1h, DECCKM)
#define IBMCON_MODE_ICE 0x10            //   bit 4: blink is a bright background
#define IBMCMD_READTEXT 0x7FE3          // ibmcon.device 1.11: row io_Offset, 4 bytes a cell
#define IBMCMD_GETDAMAGE 0x7FE4         // ibmcon.device 1.13: the rows drawn since the last call

#define IBMCON_STYLES (FSF_UNDERLINED | FSF_ITALIC)     // a cell's flags have the same bits

static UBYTE ibmconPens[16];            // the pens ibmcon draws the ANSI colours with
static BOOL  ibmconDamage = FALSE;      // the open ibmcon answers IBMCMD_GETDAMAGE
static WORD  ibmconCols, ibmconRows;
static WORD  ibmconCurX, ibmconCurY;    // its cursor, from 0
static WORD  ibmconSkipX, ibmconSkipY = -1;     // the cell left out under the cursor (-1: none)
static BOOL  ibmconIce;

static void TerminalGrid(UWORD *cols, UWORD *rows);
static void SelectionHide(void);

// shortcut: 256 rows; a taller console answers IOERR_BADLENGTH and keeps the
// nearest pens. The copper has 128 rows (ca_amiga.c), raise both together.
static struct { UWORD rows, top, bottom; WORD n; UBYTE row[256]; } ibmconDrawn;

#define IBMCON_ROW_DRAWN 1              // ibmconDrawn.row for IbmconCopperRows():
#define IBMCON_ROW_WHOLE 2              // every cell again

struct IbmconRow {                      // a row as read back; its cells follow
    WORD n;
    struct CaRow colours;
};

static BOOL IbmconAsk(UWORD command, APTR data, ULONG length, ULONG offset)
{
    writeConsoleReq->io_Command = command;
    writeConsoleReq->io_Data    = data;
    writeConsoleReq->io_Length  = length;
    writeConsoleReq->io_Offset  = offset;
    DoIO((struct IORequest *)writeConsoleReq);
    return writeConsoleReq->io_Error == 0;
}

static BOOL IbmconDamage(void)
{
    return IbmconAsk(IBMCMD_GETDAMAGE, &ibmconDrawn, sizeof(ibmconDrawn), 0);
}

// The n cells of row y (from 0) in its copper colours: every one (whole), else
// those ibmcon's own pens are wrong for, and cell force (-1: none).
static void IbmconCopperRow(WORD y, const UBYTE *cells, WORD n, BOOL whole, WORD force)
{
    char text[SCREENFONT_MAX_COLS];
    struct RastPort rp = *win->RPort;
    WORD xs = rp.Font->tf_XSize, x, start = 0, run = 0;
    UBYTE f = 0, b = 0, s = 0, f0 = 0, b0 = 0, s0 = 0;
    BOOL ours = FALSE, other = FALSE;   // DCTelnet's to draw; in other pens than ibmcon's

    VtRowColoursBegin(y, ibmconPens[0]);

    rp.Mask = 0xFF;
    SetDrMd(&rp, JAM2);
    for (x = 0; x <= n; x++)
    {
        const UBYTE *cell = cells + x * 4;
        BOOL draw;

        // a cell with its neighbour's colours and flags has its pens too
        if (x < n && (!x || cell[1] != cell[-3] || cell[2] != cell[-2] || cell[3] != cell[-1]))
        {
            UBYTE fg, bg;

            ours = Vt_ConsoleCell(cell, ibmconIce, &fg, &bg);
            if (ours && vtRowN)
                Vt_RowPens(vtRowShown, vtRowN, vtCopperRgb, vtRowPen, vtCanon[fg], vtCanon[bg], &f, &b);
            else if (ours)
            {
                WORD pen = ca_pen(vtCopper, y, vtCanon[fg]);

                f = pen >= 0 ? (UBYTE)pen : ibmconPens[fg];
                pen = ca_pen(vtCopper, y, vtCanon[bg]);
                b = pen >= 0 ? (UBYTE)pen : ibmconPens[bg];
            }
            s = cell[3] & IBMCON_STYLES;
            other = ours && (f != ibmconPens[fg] || b != ibmconPens[bg]);
        }
        draw = x < n && ours && (whole || other || x == force);
        if (x < n && ours && y == ibmconCurY && x == ibmconCurX)
        {
            // shortcut: also when the BBS hid the cursor, which ibmcon does not
            // tell; the cell is drawn when the cursor leaves. Needs a mode bit.
            ibmconSkipX = x;
            ibmconSkipY = y;
            draw = FALSE;
        }
        if (run && (!draw || f != f0 || b != b0 || s != s0))
        {
            SetAPen(&rp, f0);
            SetBPen(&rp, b0);
            SetSoftStyle(&rp, s0, IBMCON_STYLES);
            Move(&rp, start * xs, y * rp.Font->tf_YSize + rp.Font->tf_Baseline);
            Text(&rp, text + start, run);
            run = 0;
        }
        if (draw)
        {
            if (!run)
            {
                start = x;
                f0 = f;
                b0 = b;
                s0 = s;
            }
            text[x] = (char)cell[0];
            run++;
        }
    }
}

// The rows marked in ibmconDrawn.row, after the scroll in ibmconDrawn. force:
// a cell of row forceY to draw in any case (-1: none).
//
// Every row is read before the copper hears of the first change. Its worker
// then builds the whole window's list, which takes a 68000 longer than a time
// slice; ibmcon's process answers at the same priority, so each row read after
// that waits behind the worker, for a list the next row makes stale again.
static void IbmconCopperRows(WORD force, WORD forceY)
{
    ULONG cellBytes = (ULONG)ibmconCols * 4, stride = sizeof(struct IbmconRow) + cellBytes, count = 0;
    unsigned char exact[16];
    UWORD cnt[16];
    UBYTE *rows, *p;
    WORD y;

    for (y = 0; y < ibmconRows; y++)
        if (ibmconDrawn.row[y])
            count++;
    rows = count ? (UBYTE *)AllocVec(count * stride, MEMF_ANY) : NULL;
    if (count && !rows)
        vtCopperStale = TRUE;           // IbmconCopperTick() tries again
    VtExactPens(exact);
    for (y = 0, p = rows; rows && y < ibmconRows; y++)
    {
        struct IbmconRow *r = (struct IbmconRow *)p;

        if (!ibmconDrawn.row[y])
            continue;
        if (!IbmconAsk(IBMCMD_READTEXT, r + 1, cellBytes, (ULONG)y + 1))
        {
            ibmconDrawn.row[y] = 0;
            continue;
        }
        r->n = (WORD)(writeConsoleReq->io_Actual / 4);
        Vt_ConsoleCount((UBYTE *)(r + 1), r->n, ibmconIce, vtCanon, cnt);
        ca_assign(cnt, exact, 16, ca_k(vtCopper), &r->colours);
        p += stride;
    }

    if (ibmconDrawn.n)
        ca_scroll(vtCopper, (WORD)(ibmconDrawn.top - 1), (WORD)ibmconDrawn.bottom, ibmconDrawn.n);
    if (!rows)
        return;
    for (y = 0, p = rows; y < ibmconRows; y++)
        if (ibmconDrawn.row[y])
        {
            struct CaRow *colours = &((struct IbmconRow *)p)->colours;
            WORD pen[CA_MAXK], i;

            for (i = 0; i < colours->n; i++)
                pen[i] = ca_pen(vtCopper, y, colours->col[i]);
            Vt_KeepCopperPens(colours, pen, ca_pens(vtCopper));
            if (ca_row(vtCopper, y, colours, vtCopperRgb))
                ibmconDrawn.row[y] = IBMCON_ROW_WHOLE;
            p += stride;
        }
    for (y = 0, p = rows; y < ibmconRows; y++)
        if (ibmconDrawn.row[y])
        {
            struct IbmconRow *r = (struct IbmconRow *)p;

            IbmconCopperRow(y, (UBYTE *)(r + 1), r->n, ibmconDrawn.row[y] == IBMCON_ROW_WHOLE,
                            y == forceY ? force : -1);
            p += stride;
        }
    FreeVec(rows);
}

// The window's text area, and ibmcon's cursor and modes, before rows are drawn.
static BOOL IbmconCopperBegin(void)
{
    BOOL gzz = (win->Flags & WFLG_GIMMEZEROZERO) != 0;
    struct TextFont *font = win->RPort->Font;
    UWORD cols, rows;

    TerminalGrid(&cols, &rows);
    ibmconCols = cols > SCREENFONT_MAX_COLS ? SCREENFONT_MAX_COLS : (WORD)cols;
    ibmconRows = rows > sizeof(ibmconDrawn.row) ? (WORD)sizeof(ibmconDrawn.row) : (WORD)rows;
    ca_geometry(vtCopper, gzz ? win->BorderLeft : 0, gzz ? win->BorderTop : 0,
                font->tf_XSize, font->tf_YSize, ibmconCols, ibmconRows);
    if (!IbmconAsk(IBMCMD_GETCURSOR, NULL, 0, 0))
        return FALSE;
    ibmconCurY = (WORD)((writeConsoleReq->io_Actual >> 16) - 1);
    ibmconCurX = (WORD)((writeConsoleReq->io_Actual & 0xFFFF) - 1);
    if (!IbmconAsk(IBMCMD_GETMODES, NULL, 0, 0))
        return FALSE;
    ibmconIce = (writeConsoleReq->io_Actual & IBMCON_MODE_ICE) != 0;
    return TRUE;
}

// The rows with copper colours (all: every row) again.
static void IbmconCopperAgain(BOOL all)
{
    WORD y;

    for (y = 0; y < ibmconRows; y++)
        ibmconDrawn.row[y] = all || ca_lit(vtCopper, y) ? IBMCON_ROW_WHOLE : 0;
    ibmconDrawn.n = 0;                  // no scroll with them
    IbmconCopperRows(-1, -1);
}

// After text went to ibmcon.
static void IbmconCopperUpdate(void)
{
    WORD y, skipX, skipY, top, bottom, n;

    if (!vtCopper || !ibmconDamage || !IbmconDamage())
        return;
    top    = (WORD)(ibmconDrawn.top - 1);
    bottom = (WORD)ibmconDrawn.bottom;
    n      = ibmconDrawn.n;
    if (!IbmconCopperBegin())
        return;
    if (n && ibmconSkipY >= top && ibmconSkipY < bottom)
    {
        ibmconSkipY -= n;
        if (ibmconSkipY < top || ibmconSkipY >= bottom)
            ibmconSkipY = -1;           // scrolled away
    }
    skipX = ibmconSkipX;
    skipY = ibmconSkipY;
    if (skipX != ibmconCurX || skipY != ibmconCurY)
        ibmconSkipY = -1;               // the cursor left it: drawn below
    else
        skipY = -1;
    for (y = 0; y < ibmconRows; y++)
        ibmconDrawn.row[y] = y == skipY || (y < (WORD)ibmconDrawn.rows && ibmconDrawn.row[y])
                           ? IBMCON_ROW_DRAWN : 0;
    IbmconCopperRows(skipX, skipY);
    if (ca_flipped(vtCopper))
        IbmconCopperAgain(FALSE);
}

// VtCopperTick() for ibmcon. Its pens stay as they are: new ones would clear the console.
static void IbmconCopperTick(void)
{
    BOOL all;

    if (!vtCopper || !ibmconDamage)
        return;
    if (vtRowN && ca_recolour(vtCopper))
        VtCopperPalette(vtCopperRgb);
    all = vtCopperStale;
    if ((!ca_flipped(vtCopper) && !all) || !IbmconCopperBegin())
        return;
    vtCopperStale = FALSE;
    SelectionHide();
    IbmconCopperAgain(all);
}
