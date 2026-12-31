/* src/vtpens.c -- see vtpens.h. */
#include <stddef.h>
#include <string.h>
#include "vtpens.h"

ULONG Vt_Xterm256Rgb(int index)
{
    static const UBYTE level[6] = { 0, 95, 135, 175, 215, 255 };

    if (index >= 232)
    {
        ULONG g = (ULONG)(8 + 10 * (index - 232));
        return (g << 16) | (g << 8) | g;
    }
    index -= 16;
    return ((ULONG)level[(index / 36) % 6] << 16) | ((ULONG)level[(index / 6) % 6] << 8)
         | (ULONG)level[index % 6];
}

UBYTE Vt_PenFor(vt_color c, const UWORD ansi[16])
{
    long r, g, b, best = 0x7FFFFFFFL;
    ULONG rgb;
    int pen, bestPen = 0;

    if (c == VT_COLOR_DEFAULT)    return 7;
    if (c == VT_COLOR_DEFAULT_BG) return 0;
    if (c < 16)                   return (UBYTE)c;
    rgb = c < 256 ? Vt_Xterm256Rgb((int)c) : (ULONG)VT_RGB_OF(c);
    r = (long)((rgb >> 16) & 0xFF);
    g = (long)((rgb >> 8) & 0xFF);
    b = (long)(rgb & 0xFF);
    for (pen = 0; pen < 16; pen++)
    {
        long dr = r - (long)(((ansi[pen] >> 8) & 15) * 17);
        long dg = g - (long)(((ansi[pen] >> 4) & 15) * 17);
        long db = b - (long)((ansi[pen] & 15) * 17);
        long d = dr * dr + dg * dg + db * db;

        if (d < best)
        {
            best = d;
            bestPen = pen;
        }
    }
    return (UBYTE)bestPen;
}

static void CountPen(vt_color c, BOOL exact256, const UWORD ansi[16], UWORD cnt[16], UWORD weight)
{
    if (exact256 && c >= 16 && c != VT_COLOR_DEFAULT && c != VT_COLOR_DEFAULT_BG)
        return;
    cnt[Vt_PenFor(c, ansi)] += weight;
}

/* The colours a cell is drawn with; TRUE when its text colour shows. */
static BOOL CellColours(const vt_term *t, vt_cell cell, BOOL steady, vt_color *fg, vt_color *bg)
{
    if (steady)
        cell.attr &= (vt_attr)~VT_ATTR_BLINK;
    vt_resolve_colors(t, &cell, fg, bg);
    return cell.ch != ' ' || (cell.attr & VT_ATTR_UNDERLINE) != 0;
}

void Vt_CountPens(const vt_term *t, const vt_cell *cells, int n, BOOL steady,
                  BOOL exact256, const UWORD ansi[16], UWORD cnt[16])
{
    int i;

    for (i = 0; i < 16; i++)
        cnt[i] = 0;
    for (i = 0; i < n; i++)
    {
        vt_color fg, bg;

        if (CellColours(t, cells[i], steady, &fg, &bg))
            CountPen(fg, exact256, ansi, cnt, 1);
        CountPen(bg, exact256, ansi, cnt, 2);
    }
}

UBYTE Vt_ColourIndex(vt_color c)
{
    if (c == VT_COLOR_DEFAULT)    return 7;
    if (c == VT_COLOR_DEFAULT_BG) return 0;
    return c < 256 ? (UBYTE)c : (UBYTE)vt_rgb_to_256(VT_RGB_OF(c));
}

void Vt_CopperPalette(const UWORD ansi[16], UWORD rgb12[256], UBYTE canon[256])
{
    int i, j;

    for (i = 0; i < 256; i++)
    {
        /* the 6x6x6 cube (16-231) has no equal colours of its own */
        int end = i > 15 && i < 232 ? 16 : i;

        if (i < 16)
            rgb12[i] = ansi[i] & 0xFFF;
        else
        {
            ULONG rgb = Vt_Xterm256Rgb(i);
            rgb12[i] = (UWORD)((rgb >> 12 & 0xF00) | (rgb >> 8 & 0xF0) | (rgb >> 4 & 0xF));
        }
        for (j = 0; j < end && rgb12[j] != rgb12[i]; j++)
            ;
        canon[i] = (UBYTE)(j < end ? j : i);
    }
}

/* Cells looked at for row->load: the copper's last load lands CA_MAXK - 1
 * MOVEs of 16 hires pixels into the text at most, before column 16. */
#define VT_LOAD_CELLS (2 * CA_MAXK)

/* The cell's copper pens, its background before its text (text only when
 * lit), into row->load behind the *got there, once each: TRUE when every pen
 * of the row is there. */
static BOOL LoadPens(struct CaRow *row, WORD *got, UBYTE fg, UBYTE bg, BOOL lit)
{
    WORD part, i, j;

    for (part = 0; part < (lit ? 2 : 1); part++)
        for (i = 0; i < row->n; i++)
            if (row->col[i] == (part ? fg : bg))
            {
                for (j = 0; j < *got && row->load[j] != i; j++)
                    ;
                if (j == *got)
                    row->load[(*got)++] = (UBYTE)i;
            }
    return *got == row->n;
}

void Vt_RowColours(const vt_term *t, const vt_cell *cells, int n, BOOL steady,
                   const UBYTE canon[256], const UBYTE exact[256], WORD k,
                   struct CaRow *row)
{
    static UWORD weight[256];           /* all 0 between calls */
    UBYTE used[256];
    UWORD cnt[256];
    WORD i, nUsed = 0, got = 0;

    for (i = 0; i < n; i++)
    {
        vt_color c[2];
        WORD part = CellColours(t, cells[i], steady, &c[0], &c[1]) ? 0 : 1;

        for (; part < 2; part++)
        {
            UBYTE col = canon[Vt_ColourIndex(c[part])];

            if (exact[col])
                continue;
            if (!weight[col])
                used[nUsed++] = col;
            weight[col] += (UWORD)(1 + part);
        }
    }
    for (i = 0; i < nUsed; i++)
    {
        cnt[i] = weight[used[i]];
        weight[used[i]] = 0;
    }
    ca_assign(cnt, NULL, nUsed, k, row);
    for (i = 0; i < row->n; i++)
        row->col[i] = used[row->col[i]];
    for (i = 0; i < n && i < VT_LOAD_CELLS; i++)
    {
        vt_color fg, bg;
        BOOL lit = CellColours(t, cells[i], steady, &fg, &bg);

        if (LoadPens(row, &got, canon[Vt_ColourIndex(fg)], canon[Vt_ColourIndex(bg)], lit))
            break;
    }
}

static WORD Distance12(UWORD a, UWORD b)
{
    WORD dr = (WORD)((a >> 8 & 15) - (b >> 8 & 15));
    WORD dg = (WORD)((a >> 4 & 15) - (b >> 4 & 15));
    WORD db = (WORD)((a & 15) - (b & 15));

    return (WORD)(dr * dr + dg * dg + db * db);
}

UBYTE Vt_NearestPen(const UWORD *shown, WORD n, UWORD rgb12, WORD not)
{
    WORD pen, best = 0x7FFF;
    UBYTE bestPen = 0;

    for (pen = 0; pen < n; pen++)
    {
        WORD d = Distance12(shown[pen], rgb12);

        if (pen != not && d < best)
        {
            best = d;
            bestPen = (UBYTE)pen;
        }
    }
    return bestPen;
}

#define CONSOLE_UNDERLINE 0x01
#define CONSOLE_REVERSE   0x20
#define CONSOLE_BLINK     0x40

BOOL Vt_ConsoleCell(const UBYTE cell[4], BOOL ice, BOOL selected, UBYTE *fg, UBYTE *bg)
{
    BOOL reverse = ((cell[3] & CONSOLE_REVERSE) != 0) != selected;

    *fg = cell[reverse ? 2 : 1] & 15;
    *bg = cell[reverse ? 1 : 2] & 15;
    return ice || !(cell[3] & CONSOLE_BLINK);
}

void Vt_ConsoleCount(const UBYTE *cells, WORD n, BOOL ice, const UBYTE canon[256],
                     UWORD cnt[16])
{
    UWORD *text = cnt, *paper = cnt;    /* the counters of the cell's colours */
    UBYTE fg, bg, a1 = 0, a2 = 0, a3 = 0;
    BOOL ours = FALSE;
    WORD i;

    for (i = 0; i < 16; i++)
        cnt[i] = 0;
    for (i = 0; i < n; i++, cells += 4)
    {
        /* a cell with its neighbour's colours and flags counts for the same two */
        if (!i || cells[1] != a1 || cells[2] != a2 || cells[3] != a3)
        {
            a1 = cells[1];
            a2 = cells[2];
            a3 = cells[3];
            ours = Vt_ConsoleCell(cells, ice, FALSE, &fg, &bg);
            text = &cnt[canon[fg]];
            paper = &cnt[canon[bg]];
        }
        if (!ours)
            continue;
        *paper += 2;
        if (cells[0] != ' ' || (a3 & CONSOLE_UNDERLINE))
            ++*text;
    }
}

void Vt_ConsoleLoadOrder(const UBYTE *cells, WORD n, BOOL ice, const UBYTE canon[256],
                         struct CaRow *row)
{
    UBYTE fg, bg;
    WORD i, got = 0;

    memset(row->load, 0, sizeof(row->load));
    for (i = 0; i < n && i < VT_LOAD_CELLS; i++, cells += 4)
        if (Vt_ConsoleCell(cells, ice, FALSE, &fg, &bg)
            && LoadPens(row, &got, canon[fg], canon[bg], cells[0] != ' ' || (cells[3] & CONSOLE_UNDERLINE)))
            break;
}

void Vt_KeepCopperPens(struct CaRow *row, const WORD pen[], const UBYTE *pens)
{
    struct CaRow ranked = *row;
    UBYTE placed[CA_MAXK] = { 0 }, taken[CA_MAXK] = { 0 };
    WORD i, j;

    for (i = 0; i < ranked.n; i++)
        for (j = 0; j < ranked.n; j++)
            if (pen[i] == (WORD)pens[j])
            {
                row->col[j] = ranked.col[i];
                placed[i] = taken[j] = 1;
            }
    for (i = j = 0; i < ranked.n; i++)
        if (!placed[i])
        {
            while (taken[j])
                j++;
            row->col[j++] = ranked.col[i];
        }
}

#define VT_LOOKS_DIFFERENT 48           /* 4 of 15 steps on every gun */

void Vt_RowPens(const UWORD *shown, WORD n, const UWORD rgb12[256], UBYTE cache[256],
                UBYTE f, UBYTE b, UBYTE *fgPen, UBYTE *bgPen)
{
    if (cache[b] == 0xFF)
        cache[b] = Vt_NearestPen(shown, n, rgb12[b], -1);
    if (cache[f] == 0xFF)
        cache[f] = Vt_NearestPen(shown, n, rgb12[f], -1);
    *bgPen = cache[b];
    *fgPen = cache[f];
    if (*fgPen == *bgPen && Distance12(rgb12[f], rgb12[b]) >= VT_LOOKS_DIFFERENT)
        *fgPen = Vt_NearestPen(shown, n, rgb12[f], *bgPen);
}

BOOL Vt_SameShown(const UWORD *shown, WORD n, UWORD *known)
{
    BOOL same = TRUE;
    WORD i;

    for (i = 0; i < n; i++)
        if (known[i] != shown[i])
        {
            known[i] = shown[i];
            same = FALSE;
        }
    return same;
}

#ifndef HAM_KEY
#define HAM_KEY 0x00000800UL
#endif
#ifndef EXTRAHALFBRITE_KEY
#define EXTRAHALFBRITE_KEY 0x00000080UL
#endif

BOOL Vt_ObtainsPens(ULONG depth, ULONG modeId, UWORD gfxVersion)
{
    if (gfxVersion < 39 || depth <= 4)
        return FALSE;
    return (modeId & (HAM_KEY | EXTRAHALFBRITE_KEY)) == 0;
}
