/* tests/test_vtpens.c -- MA2-7: the screen pen for a 256-colour or 24-bit
 * cell colour on the 16-pen screen. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "vtpens.h"

/* The default AnsiColors: pen n holds the standard ANSI colour n (RGB4). */
static const UWORD ansi[16] = {
    0x000, 0xA00, 0x0A0, 0xA50, 0x00A, 0xA0A, 0x0AA, 0xAAA,
    0x555, 0xF55, 0x5F5, 0xFF5, 0x55F, 0xF5F, 0x5FF, 0xFFF
};

static void test_xterm_table_matches_the_engine(void)
{
    int i;

    assert(Vt_Xterm256Rgb(16) == 0x000000UL);
    assert(Vt_Xterm256Rgb(231) == 0xFFFFFFUL);
    assert(Vt_Xterm256Rgb(196) == 0xFF0000UL);
    assert(Vt_Xterm256Rgb(67) == 0x5F87AFUL);
    assert(Vt_Xterm256Rgb(232) == 0x080808UL);
    assert(Vt_Xterm256Rgb(255) == 0xEEEEEEUL);
    /* the engine's own RGB -> index map is the inverse on the whole range */
    for (i = 16; i < 256; i++)
        assert(vt_rgb_to_256((vt_u32)Vt_Xterm256Rgb(i)) == i);
}

static void test_defaults_and_low_colours(void)
{
    int i;

    assert(Vt_PenFor(VT_COLOR_DEFAULT, ansi) == 7);
    assert(Vt_PenFor(VT_COLOR_DEFAULT_BG, ansi) == 0);
    for (i = 0; i < 16; i++)
        assert(Vt_PenFor((vt_color)i, ansi) == i);
}

static void test_256_colours_take_the_nearest_pen(void)
{
    assert(Vt_PenFor(16, ansi) == 0);           /* 000000 -> black */
    assert(Vt_PenFor(231, ansi) == 15);         /* FFFFFF -> bright white */
    assert(Vt_PenFor(196, ansi) == 1);          /* FF0000: red AA0000 is 85 away, FF5555 is 120 */
    assert(Vt_PenFor(21, ansi) == 4);           /* 0000FF -> blue 0000AA */
    assert(Vt_PenFor(244, ansi) == 7);          /* 808080: AAAAAA is 73 away, 555555 is 75 */
}

static void test_24_bit_matches_the_same_256_colour(void)
{
    assert(Vt_PenFor(VT_RGB(0xFF, 0x00, 0x00), ansi) == Vt_PenFor(196, ansi));
    assert(Vt_PenFor(VT_RGB(0xFF, 0x00, 0x00), ansi) == 1);
    assert(Vt_PenFor(VT_RGB(0x00, 0x00, 0x00), ansi) == 0);
    assert(Vt_PenFor(VT_RGB(0xFF, 0xFF, 0xFF), ansi) == 15);
    assert(Vt_PenFor(VT_RGB(0x00, 0xAA, 0x00), ansi) == 2);   /* exact pen 2 */
}

static void test_count_pens_for_the_copper(void)
{
    vt_callbacks cb;
    vt_term *t;
    UWORD cnt[16];
    int n;
    const vt_cell *c;
    const char *s = "\033[31mab\033[42m \033[0;38;5;196mc\033[0;5;44m ";

    memset(&cb, 0, sizeof cb);
    t = vt_new(8, 2, 0, &cb, NULL);
    vt_write(t, (const vt_u8 *)s, (long)strlen(s));
    c = vt_row(t, 0, &n);
    Vt_CountPens(t, c, n, TRUE, FALSE, ansi, cnt);
    assert(cnt[1] == 3);        /* a, b and the nearest pen of colour 196 */
    assert(cnt[2] == 2);        /* a blank: its background only */
    assert(cnt[4] == 2 && cnt[12] == 0);        /* steady blink: no bright background */
    assert(cnt[7] == 0 && cnt[0] == 2 * 6);     /* blank cells draw no text */
    Vt_CountPens(t, c, n, TRUE, TRUE, ansi, cnt);
    assert(cnt[1] == 2);        /* colour 196 has its own pen */
    vt_free(t);
}

/* DCTelnet's own 4 colour screen: pen 0 is black, pens 1-3 are the copper's. */
static void test_a_row_of_256_colours_on_4_pens(void)
{
    static const UWORD ansi12[16] = {
        0x000, 0xA00, 0x0A0, 0xA50, 0x00A, 0xA0A, 0x0AA, 0xAAA,
        0x555, 0xF55, 0x5F5, 0xFF5, 0x55F, 0xF5F, 0x5FF, 0xFFF
    };
    const char *s = "\033[38;5;196mabcd\033[48;5;21m   \033[0;38;2;0;255;0mef\033[0;32mg\033[0m";
    vt_callbacks cb;
    vt_term *t;
    UWORD rgb12[256], shown[4] = { 0, 0, 0, 0 };
    UBYTE canon[256], exact[256] = { 1 }, cache[256], f, b;
    struct CaRow row;
    const vt_cell *c;
    int i, n;

    Vt_CopperPalette(ansi12, rgb12, canon);
    assert(rgb12[4] == 0x00A && rgb12[196] == 0xF00 && rgb12[21] == 0x00F);
    assert(canon[196] == 196);
    assert(canon[16] == 0 && canon[231] == 15);     /* the same black and white */
    assert(Vt_ColourIndex(VT_COLOR_DEFAULT) == 7 && Vt_ColourIndex(VT_COLOR_DEFAULT_BG) == 0);
    assert(Vt_ColourIndex(VT_RGB(0, 255, 0)) == 46);

    memset(&cb, 0, sizeof cb);
    t = vt_new(12, 1, 0, &cb, NULL);
    vt_write(t, (const vt_u8 *)s, (long)strlen(s));
    c = vt_row(t, 0, &n);
    for (i = 0; i < 2; i++) {       /* twice: nothing is left from the row before */
        Vt_RowColours(t, c, n, TRUE, canon, exact, 3, &row);
        assert(row.n == 3);
        assert(row.col[0] == 21 && row.col[1] == 196 && row.col[2] == 46);  /* 6, 4 and 2; dark green 1 */
        assert(row.load[0] == 1 && row.load[1] == 0 && row.load[2] == 2);  /* by column: 196, 21, 46 */
    }
    vt_free(t);

    for (i = 0; i < 3; i++)
        shown[1 + i] = rgb12[row.col[i]];
    memset(cache, 0xFF, sizeof cache);
    Vt_RowPens(shown, 4, rgb12, cache, 196, 21, &f, &b);
    assert(f == 2 && b == 1);
    Vt_RowPens(shown, 4, rgb12, cache, 2, 0, &f, &b);
    assert(f == 3 && b == 0);       /* dark green: the row's nearest is bright green */
    Vt_RowPens(shown, 4, rgb12, cache, 6, 21, &f, &b);
    assert(b == 1 && f == 3);       /* cyan is as near to the blue it stands on: green, to be readable */
    Vt_RowPens(shown, 4, rgb12, cache, 21, 21, &f, &b);
    assert(f == 1 && b == 1);       /* hidden text stays hidden */
    assert(Vt_NearestPen(shown, 4, 0xF00, 2) != 2);
}

static void test_ibmcon_cells_for_the_copper(void)
{
    static const UBYTE cells[] = {
        'a', 12, 1, 0,          /* text 1, background 2 */
        ' ', 12, 1, 0,          /* a space shows no text */
        ' ', 12, 1, 0x01,       /* unless it is underlined */
        'b', 12, 1, 0x20,       /* reverse */
        'c', 3, 5, 0x40,        /* blinks: ibmcon draws it */
        'd', 9, 0, 0            /* colour 9 looks like 4 here */
    };
    UBYTE canon[256], fg, bg;
    UWORD cnt[16];
    int i;

    for (i = 0; i < 256; i++)
        canon[i] = (UBYTE)i;
    canon[9] = 4;
    Vt_ConsoleCount(cells, 6, FALSE, canon, cnt);
    assert(cnt[12] == 1 + 0 + 1 + 2 && cnt[1] == 2 + 2 + 2 + 1);
    assert(cnt[3] == 0 && cnt[5] == 0 && cnt[4] == 1 && cnt[9] == 0 && cnt[0] == 2);
    Vt_ConsoleCount(cells, 6, TRUE, canon, cnt);
    assert(cnt[3] == 1 && cnt[5] == 2);

    assert(Vt_ConsoleCell(cells + 12, FALSE, FALSE, &fg, &bg) && fg == 1 && bg == 12);
    assert(!Vt_ConsoleCell(cells + 16, FALSE, FALSE, &fg, &bg));
    assert(Vt_ConsoleCell(cells + 16, TRUE, FALSE, &fg, &bg) && fg == 3 && bg == 5);
}

/* rig 6 run 3 (LeftEdge 40): the first glyph showed its pen's stock colour when the row's first coloured column sat on
 * a pen loaded after the others. Run 7: a third colour's pen loaded too late for column 3. The copper loads the pens in
 * row.load's order. */
static void test_the_pens_load_in_the_order_the_columns_show_them(void)
{
    static const UBYTE plain[] = {
        ' ', 7, 0, 0,           /* nothing coloured: grey on black, no copper colour */
        'p', 2, 0, 0,           /* the first coloured column: text 2 */
        'l', 5, 0, 0
    }, paper[] = {
        ' ', 2, 5, 0,           /* a space: its background 5 shows, its text does not */
        'x', 2, 0, 0
    }, page1[] = {              /* label 7, text 1, black on 2: ranked 2, 1, 7 */
        '1', 7, 0, 0,
        ' ', 7, 0, 0,
        'T', 1, 0, 0,
        'B', 0, 2, 0
    };
    UBYTE canon[256], far[4 * 40];
    struct CaRow row = { 2, { 5, 2 }, { 0 } }, three = { 3, { 2, 1, 7 }, { 0 } };
    int i;

    for (i = 0; i < 256; i++)
        canon[i] = (UBYTE)i;
    Vt_ConsoleLoadOrder(plain, 3, FALSE, canon, &row);
    assert(row.load[0] == 1 && row.load[1] == 0);
    Vt_ConsoleLoadOrder(paper, 2, FALSE, canon, &row);
    assert(row.load[0] == 0 && row.load[1] == 1);
    Vt_ConsoleLoadOrder(page1, 4, FALSE, canon, &three);
    assert(three.load[0] == 2 && three.load[1] == 1 && three.load[2] == 0);
    for (i = 0; i < 40; i++)    /* a colour past every load's landing place moves nothing */
        memcpy(far + 4 * i, i < 39 ? plain : plain + 4, 4);
    Vt_ConsoleLoadOrder(far, 40, FALSE, canon, &row);
    assert(row.load[0] == 0 && row.load[1] == 0);
    row.n = 0;
    Vt_ConsoleLoadOrder(plain, 3, FALSE, canon, &row);
    assert(row.load[0] == 0);   /* no copper colour: pen 0 */
}

/* COPPER-SELECTION: a selected cell shows its own two colours swapped, in the
 * pens its copper row has for them. The old COMPLEMENT fill took pens 1 and 2
 * to 14 and 13, which this row's copper made the same white: white on white. */
static void test_a_selected_cell_swaps_its_colours_on_a_copper_row(void)
{
    static const UBYTE cell[4] = { 'B', 15, 4, 0 }, reversed[4] = { 'B', 15, 4, 0x20 };
    UWORD shown[16], rgb12[256];
    UBYTE cache[256], fg, bg, f, b;
    int i;

    for (i = 0; i < 16; i++)
        shown[i] = 0x888;
    shown[1] = 0xFFF;                   /* the copper's pens on this row */
    shown[2] = 0x00A;
    shown[13] = shown[14] = 0xFFF;      /* 2 ^ 15 and 1 ^ 15 */
    for (i = 0; i < 256; i++)
        rgb12[i] = 0x888;
    rgb12[15] = 0xFFF;
    rgb12[4] = 0x00A;
    memset(cache, 0xFF, sizeof(cache));
    assert(shown[1 ^ 15] == shown[2 ^ 15]);     /* what the complement showed */

    assert(Vt_ConsoleCell(cell, FALSE, TRUE, &fg, &bg) && fg == 4 && bg == 15);
    Vt_RowPens(shown, 16, rgb12, cache, fg, bg, &f, &b);
    assert(f != b && shown[f] == 0x00A && shown[b] == 0xFFF);
    assert(Vt_ConsoleCell(cell, FALSE, FALSE, &fg, &bg) && fg == 15 && bg == 4);
    assert(Vt_ConsoleCell(reversed, FALSE, TRUE, &fg, &bg) && fg == 15 && bg == 4);
}

static void test_a_row_keeps_the_pens_of_its_colours(void)
{
    static const UBYTE pens[4] = { 4, 5, 6, 7 };
    static const WORD swapped[4] = { 5, 4, 6, -1 }, gone[2] = { 7, 4 }, none[4] = { -1, -1, -1, -1 };
    struct CaRow row = { 4, { 1, 2, 3, 12 }, { 0 } };
    struct CaRow two = { 2, { 9, 10 }, { 0 } };

    Vt_KeepCopperPens(&row, none, pens);        /* a new row: by rank */
    assert(row.n == 4 && row.col[0] == 1 && row.col[1] == 2 && row.col[2] == 3 && row.col[3] == 12);
    Vt_KeepCopperPens(&row, swapped, pens);     /* only 12 is new */
    assert(row.n == 4 && row.col[0] == 2 && row.col[1] == 1 && row.col[2] == 3 && row.col[3] == 12);
    Vt_KeepCopperPens(&two, gone, pens);        /* pen 7 is past the two colours */
    assert(two.n == 2 && two.col[0] == 10 && two.col[1] == 9);
}

static void test_a_row_with_the_same_colours_keeps_the_pens_found(void)
{
    static const UWORD row[4] = { 0x000, 0xAAA, 0xF00, 0x00F }, next[4] = { 0x000, 0xAAA, 0xF00, 0x0F0 };
    UWORD known[4] = { 0xFFFF, 0, 0, 0 };

    assert(!Vt_SameShown(row, 4, known));       /* nothing known yet */
    assert(Vt_SameShown(row, 4, known));
    assert(!Vt_SameShown(next, 4, known));      /* one pen shows another colour */
    assert(Vt_SameShown(next, 4, known) && !Vt_SameShown(row, 4, known));
}

int main(void)
{
    test_a_row_with_the_same_colours_keeps_the_pens_found();
    test_a_row_keeps_the_pens_of_its_colours();
    test_a_selected_cell_swaps_its_colours_on_a_copper_row();
    test_ibmcon_cells_for_the_copper();
    test_the_pens_load_in_the_order_the_columns_show_them();
    test_a_row_of_256_colours_on_4_pens();
    test_count_pens_for_the_copper();
    test_xterm_table_matches_the_engine();
    test_defaults_and_low_colours();
    test_256_colours_take_the_nearest_pen();
    test_24_bit_matches_the_same_256_colour();
    printf("vtpens: all assertions passed\n");
    return 0;
}
