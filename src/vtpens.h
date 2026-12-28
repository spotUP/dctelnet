/* src/vtpens.h -- the screen pen for a cell colour. Pure, unit-tested on the
 * host. The engine hands over a palette index (0-255), a direct colour
 * (VT_COLOR_RGB | 0xRRGGBB) or a default; the screen has the 16 ANSI colours
 * in pens 0-15 (prefs.AnsiColors). */
#ifndef VTPENS_H
#define VTPENS_H

#include <exec/types.h>
#include "vtengine.h"
#include "ca.h"

/* The pen: VT_COLOR_DEFAULT is 7, VT_COLOR_DEFAULT_BG 0, 0-15 themselves,
 * 16-255 the xterm 256-colour table's RGB and a direct colour its own RGB,
 * then the nearest of the 16 pens by squared RGB distance (the lowest pen
 * wins a tie). ansi: the 16 pens as RGB4, pen n holds ANSI colour n. */
UBYTE Vt_PenFor(vt_color c, const UWORD ansi[16]);

/* Copper colours: the weight of each of the 16 pens in a row of n cells,
 * drawn as VtDraw() does (steady: the blink flag is dropped, not turned into
 * a bright background): 1 for a cell's text, 2 for its background. exact256:
 * colours over 15 have pens of their own (Vt_ObtainsPens()), not counted. */
void Vt_CountPens(const vt_term *t, const vt_cell *cells, int n, BOOL steady,
                  BOOL exact256, const UWORD ansi[16], UWORD cnt[16]);

/* Colours by palette index, for the copper on a screen of 16 colours or
 * fewer: 0-255, the defaults 7 and 0, a direct colour the nearest of 16-255. */
UBYTE Vt_ColourIndex(vt_color c);

/* The 12-bit colours of the 256 indices: 0-15 from ansi, the rest xterm's.
 * canon: the lowest index with the same 12 bits, which stands for it. */
void Vt_CopperPalette(const UWORD ansi[16], UWORD rgb12[256], UBYTE canon[256]);

/* The copper colours of a row of n cells: the k heaviest canonical indices
 * without a stock pen (exact), weighed as Vt_CountPens() does. */
void Vt_RowColours(const vt_term *t, const vt_cell *cells, int n, BOOL steady,
                   const UBYTE canon[256], const UBYTE exact[256], WORD k,
                   struct CaRow *row);

/* A cell as ibmcon.device's READTEXT gives it (character, text colour,
 * background, flags; bold and bright backgrounds are in the colours already):
 * its colours as shown, reversed when it is reverse, and reversed (again) when
 * it is selected: a selection swaps the cell's own two colours, so it stays
 * readable when the copper gives each row other pens. FALSE: it blinks (never
 * with ice, bright backgrounds), and ibmcon draws it. */
BOOL Vt_ConsoleCell(const UBYTE cell[4], BOOL ice, BOOL selected, UBYTE *fg, UBYTE *bg);

/* Vt_CountPens() for n such cells, by canonical colour. */
void Vt_ConsoleCount(const UBYTE *cells, WORD n, BOOL ice, const UBYTE canon[256],
                     UWORD cnt[16]);

/* row->load for n such cells: the row's pens in the order its columns show
 * their colours (a background before its lit text); the copper loads them in
 * that order, so each lands before its first column (rig 6 runs 3 and 7). */
void Vt_ConsoleLoadOrder(const UBYTE *cells, WORD n, BOOL ice, const UBYTE canon[256],
                         struct CaRow *row);

/* Colours a row keeps stay in their pens: pen[i] is the pen that shows row's
 * colour i now (-1: none), pens the copper's pens in ca_row()'s order. Ranked
 * afresh, the same colours in another order would draw the whole row again. */
void Vt_KeepCopperPens(struct CaRow *row, const WORD pen[], const UBYTE *pens);

/* The pen of 0..n-1 whose colour (shown, 12 bits) is nearest to rgb12, the
 * lowest on a tie. not: a pen to leave out, or -1. */
UBYTE Vt_NearestPen(const UWORD *shown, WORD n, UWORD rgb12, WORD not);

/* The pens for text (f) on a background (b), both canonical indices, on a row
 * whose pens show the colours shown. Colours that look different never share
 * a pen: the text then takes the nearest of the others. cache: the row's pen
 * per index, 0xFF where not known yet. */
void Vt_RowPens(const UWORD *shown, WORD n, const UWORD rgb12[256], UBYTE cache[256],
                UBYTE f, UBYTE b, UBYTE *fgPen, UBYTE *bgPen);

/* Do the n pens of a row still show the colours in known? If not, known gets
 * what they show now. While they do, Vt_RowPens' cache serves the next row. */
BOOL Vt_SameShown(const UWORD *shown, WORD n, UWORD *known);

/* Does a screen get obtained pens for the 256 colours and direct colours?
 * Yes when its palette is larger than the 16 ANSI pens: more than 4 planes
 * (32, 64, 128 or 256 colour screens, RTG true/high colour), graphics.library
 * 39 or later (ObtainBestPen exists), and the display mode is neither HAM
 * (pens are not colours there) nor Extra Half-Brite (the upper 32 pens are
 * derived copies). Otherwise the 16 ANSI pens stand in. */
BOOL Vt_ObtainsPens(ULONG depth, ULONG modeId, UWORD gfxVersion);

/* 0xRRGGBB of xterm 256-colour index 16..255 (the 6x6x6 cube, the greys). */
ULONG Vt_Xterm256Rgb(int index);

#endif /* VTPENS_H */
