/* tests/test_vtshadow.c -- the console renderers' screen kept over a display
 * reopen (src/vtshadow.c). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "vtshadow.h"
#include "ansiscan.h"

struct Sink { char buf[65536]; long len; int calls; };

static void SinkWrite(void *user, const char *data, long len)
{
    struct Sink *s = (struct Sink *)user;

    assert(s->len + len <= (long)sizeof(s->buf));
    memcpy(s->buf + s->len, data, (size_t)len);
    s->len += len;
    s->calls++;
}

/* BBS art: colours, bold, blink, reverse, underline, CP437 / Latin-1 high
 * bytes, cursor addressing, a full bottom row (whose last cell would scroll a
 * console that wraps), the cursor left mid-screen. */
static const char fixture[] =
    "\033[2J\033[H\033[1;33;44mTOP LINE\033[0m plain \033[5;31mblink\033[0m"
    "\r\n\033[7mreversed\033[0m \033[4munder\033[0m \033[1;37;41m\xb0\xb1\xb2\xdb\xc9\xcd\xbb\033[0m"
    "\033[10;30H\033[32mgreen at 10,30\033[0m"
    "\033[25;1H\033[36;45m"
    "0123456789012345678901234567890123456789012345678901234567890123456789012345678X"
    "\033[0m\033[12;40H";

static void assert_same_screen(vt_term *a, vt_term *b, BOOL cp437)
{
    int x, y, ax, ay, bx, by;

    assert(vt_cols(a) == vt_cols(b) && vt_rows(a) == vt_rows(b));
    for (y = 0; y < vt_rows(a); y++)
    {
        int na = 0, nb = 0;
        const vt_cell *ra = vt_row(a, y, &na), *rb = vt_row(b, y, &nb);

        for (x = 0; x < vt_cols(a); x++)
        {
            UBYTE ca[4] = { ' ', 7, 0, 0 }, cb[4] = { ' ', 7, 0, 0 };

            if (x < na) Shadow_Cell(a, &ra[x], cp437, ca);
            if (x < nb) Shadow_Cell(b, &rb[x], cp437, cb);
            if (memcmp(ca, cb, 4) != 0)
            {
                fprintf(stderr, "cell %d,%d: %02x %d %d %02x vs %02x %d %d %02x\n", x, y,
                        ca[0], ca[1], ca[2], ca[3], cb[0], cb[1], cb[2], cb[3]);
                assert(0);
            }
        }
    }
    vt_cursor(a, &ax, &ay);
    vt_cursor(b, &bx, &by);
    assert(ax == bx && ay == by);
}

static vt_term *Fed(BOOL cp437, const char *s, long n)
{
    vt_term *t = Shadow_NewTerm(80, 25, cp437);

    assert(t);
    vt_write(t, (const vt_u8 *)s, n);
    return t;
}

static UBYTE CellChar(vt_term *t, int x, int y, BOOL cp437)
{
    int n = 0;
    const vt_cell *r = vt_row(t, y, &n);
    UBYTE c[4];

    assert(x < n);
    Shadow_Cell(t, &r[x], cp437, c);
    return c[0];
}

static void round_trip(BOOL cp437)
{
    static struct Sink s1, s2;
    /* console.device wraps as soon as the last column is written (vtcon's amiga
     * personality does too): the fixture's full bottom row would scroll the
     * real console as well. With wrap off it stays where it was drawn. */
    static char amiga[sizeof(fixture) + 8] = "\033[?7l";
    vt_term *a, *b;
    UBYTE top[4];
    int n = 0, cx, cy;

    if (!amiga[6])
        strcat(amiga, fixture);
    a = cp437 ? Fed(TRUE, fixture, (long)sizeof(fixture) - 1) : Fed(FALSE, amiga, (long)strlen(amiga));

    s1.len = s2.len = 0;
    assert(Shadow_Serialize(a, cp437, SinkWrite, &s1) == s1.len && s1.len > 0);
    b = Fed(cp437, s1.buf, s1.len);
    assert_same_screen(a, b, cp437);
    /* The bottom row's last cell did not scroll the screen. */
    assert(CellChar(b, 0, 0, cp437) == 'T' && CellChar(b, 79, 24, cp437) == 'X');
    Shadow_Cell(b, &vt_row(b, 0, &n)[0], cp437, top);
    assert(top[1] == 3 && top[2] == 4 && (top[3] & 0x10));        /* bold yellow on blue */
    assert(CellChar(b, 0, 1, cp437) == 'r');
    if (cp437)
        assert(CellChar(b, 15, 1, TRUE) == 0xb0 && CellChar(b, 21, 1, TRUE) == 0xbb);
    else
        assert(CellChar(b, 15, 1, FALSE) == 0xb0 && CellChar(b, 18, 1, FALSE) == 0xdb);
    vt_cursor(b, &cx, &cy);
    assert(cx == 39 && cy == 11);
    /* Serialising the copy gives the same bytes: nothing drifts per reopen. */
    assert(Shadow_Serialize(b, cp437, SinkWrite, &s2) == s1.len && memcmp(s1.buf, s2.buf, (size_t)s1.len) == 0);
    vt_free(a);
    vt_free(b);
}

static void test_the_replayed_screen_matches_cell_for_cell_ibmcon(void) { round_trip(TRUE); }
static void test_the_replayed_screen_matches_cell_for_cell_console_device(void) { round_trip(FALSE); }

static void test_an_empty_screen_replays_nothing(void)
{
    static struct Sink s;
    vt_term *t = Shadow_NewTerm(80, 25, TRUE);

    s.len = 0;
    assert(Shadow_Serialize(t, TRUE, SinkWrite, &s) == 0 && s.calls == 0);
    vt_free(t);
}

/* A replay into a fresh engine: what the reopened console would show. */
static vt_term *Replayed(const struct Sink *s, BOOL cp437, int cols, int rows)
{
    vt_term *t = Shadow_NewTerm(cols, rows, cp437);

    vt_write(t, (const vt_u8 *)s->buf, s->len);
    return t;
}

static void FeedBack(void *user, const char *data, long len)
{
    SinkWrite(user, data, len);
    Shadow_Feed((const UBYTE *)data, len);     /* ConWrite feeds the shadow too */
}

static void test_a_display_reopen_on_a_console_renderer_replays_the_screen(void)
{
    static struct Sink s;
    vt_term *ref = Fed(TRUE, fixture, (long)sizeof(fixture) - 1), *shown;

    Shadow_Close();
    s.len = 0; s.calls = 0;
    assert(!Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, TRUE, SinkWrite, &s) && Shadow_Term() && s.calls == 1);    /* CSI ?33h only */
    Shadow_Feed((const UBYTE *)fixture, (long)sizeof(fixture) - 1);
    /* Tool Bar on: CloseDisplay, OpenDisplay -> the new unit gets the screen. */
    assert(Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, TRUE, FeedBack, &s) && s.calls > 2);
    shown = Replayed(&s, TRUE, 80, 25);
    assert_same_screen(ref, shown, TRUE);
    assert_same_screen(ref, Shadow_Term(), TRUE);   /* its own replay did not go back in */
    vt_free(shown);
    /* Iconified: nothing drawn, the shadow stays. */
    assert(!Shadow_DisplayOpened(ROUTE_NONE, 80, 25, TRUE, SinkWrite, &s) && Shadow_Term());
    vt_free(ref);
}

/* A reopen in another display mode: OpenDisplay() calls Shadow_Close() first,
 * so the new unit is blank (a new shadow, nothing replayed). */
static void test_a_reopen_in_another_display_mode_replays_nothing(void)
{
    static struct Sink s;

    Shadow_Close();
    Shadow_DisplayOpened(ROUTE_CONSOLE, 80, 25, TRUE, SinkWrite, &s);
    Shadow_Feed((const UBYTE *)fixture, (long)sizeof(fixture) - 1);
    Shadow_Close();                         /* the mode changed */
    s.len = 0; s.calls = 0;
    assert(!Shadow_DisplayOpened(ROUTE_CONSOLE, 80, 25, TRUE, SinkWrite, &s) && s.calls == 0);
}

static void test_switching_to_built_in_frees_the_shadow_and_replays_nothing(void)
{
    static struct Sink s;

    Shadow_Close();
    Shadow_DisplayOpened(ROUTE_CONSOLE, 80, 25, TRUE, SinkWrite, &s);
    Shadow_Feed((const UBYTE *)fixture, (long)sizeof(fixture) - 1);
    s.len = 0; s.calls = 0;
    assert(!Shadow_DisplayOpened(ROUTE_BUILTIN, 80, 25, TRUE, SinkWrite, &s) && s.calls == 0 && !Shadow_Term());
    Shadow_Feed((const UBYTE *)"x", 1);             /* no engine: nothing happens */
    assert(!Shadow_DisplayOpened(ROUTE_XEM, 80, 25, TRUE, SinkWrite, &s) && s.calls == 0 && !Shadow_Term());
}

static void test_ibmcon_to_console_device_carries_the_screen_over(void)
{
    static struct Sink s;
    const char text[] = "\033[1;32mhello\033[0m\033[3;5Hworld";
    vt_term *shown;

    Shadow_Close();
    Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, TRUE, SinkWrite, &s);
    Shadow_Feed((const UBYTE *)text, (long)sizeof(text) - 1);
    s.len = 0;
    assert(Shadow_DisplayOpened(ROUTE_CONSOLE, 80, 25, TRUE, SinkWrite, &s));
    shown = Replayed(&s, FALSE, 80, 25);
    assert(CellChar(shown, 0, 0, FALSE) == 'h' && CellChar(shown, 4, 2, FALSE) == 'w');
    vt_free(shown);
    Shadow_Close();
}

/* Full-screen off -> on (25 -> 32 rows) and a smaller window (25 -> 20): the
 * grid follows; on shrinking, vt_resize keeps the rows up to the cursor's. */
static void test_a_new_grid_size_resizes_before_the_replay(void)
{
    static struct Sink s;
    vt_term *shown;
    int i;
    char line[16];

    Shadow_Close();
    Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, TRUE, SinkWrite, &s);
    for (i = 1; i <= 25; i++)
    {
        int n = sprintf(line, "\033[%d;1HL%d", i, i);
        Shadow_Feed((const UBYTE *)line, n);
    }
    s.len = 0;
    assert(Shadow_DisplayOpened(ROUTE_IBMCON, 80, 32, TRUE, SinkWrite, &s));
    shown = Replayed(&s, TRUE, 80, 32);
    assert(vt_rows(Shadow_Term()) == 32 && CellChar(shown, 1, 0, TRUE) == '1');
    vt_free(shown);
    s.len = 0;
    assert(Shadow_DisplayOpened(ROUTE_IBMCON, 80, 20, TRUE, SinkWrite, &s));
    shown = Replayed(&s, TRUE, 80, 20);
    /* The cursor was on L25 (row 24): the bottom 20 rows stay, L6 on top. */
    assert(CellChar(shown, 0, 0, TRUE) == 'L' && CellChar(shown, 1, 0, TRUE) == '6');
    printf("shrink 32->20: top row now L%c%c\n", CellChar(shown, 1, 0, TRUE), CellChar(shown, 2, 0, TRUE));
    vt_free(shown);
    Shadow_Close();
}

/* The cost of the extra parse, against Ansi_Swap17 (the per-byte pass
 * console.device's bytes take already). Printed, not asserted. */
static void measure_feed_cost(void)
{
    static UBYTE big[1 << 20], out[(1 << 20) + ANSI_SWAP17_HELD];
    struct AnsiSwap17 sw;
    vt_term *t = Shadow_NewTerm(80, 25, TRUE);
    long i, n = 0;
    clock_t c0, c1, c2;
    int rep;

    while (n + (long)sizeof(fixture) < (long)sizeof(big))
    {
        memcpy(big + n, fixture, sizeof(fixture) - 1);
        n += (long)sizeof(fixture) - 1;
    }
    memset(&sw, 0, sizeof(sw));
    c0 = clock();
    for (rep = 0; rep < 8; rep++)
        for (i = 0; i < n; i += 1024)
            vt_write(t, big + i, n - i < 1024 ? n - i : 1024);
    c1 = clock();
    for (rep = 0; rep < 8; rep++)
        for (i = 0; i < n; i += 1024)
            Ansi_Swap17(&sw, big + i, (size_t)(n - i < 1024 ? n - i : 1024), out);
    c2 = clock();
    printf("host feed: shadow vt_write %.1f MB/s, Ansi_Swap17 %.1f MB/s (%ld bytes x 8)\n",
           8.0 * n / 1e6 / ((double)(c1 - c0) / CLOCKS_PER_SEC),
           8.0 * n / 1e6 / ((double)(c2 - c1) / CLOCKS_PER_SEC + 1e-9), n);
    vt_free(t);
}

static void test_the_replay_ends_with_the_pen_the_bbs_last_set(void)
{
    static struct Sink s;
    static const char art[] = "\033[2J\033[H\033[1;33;44mTOP";
    int k;

    for (k = 0; k < 2; k++)
    {
        BOOL cp437 = k == 0;
        vt_term *console;
        UBYTE x[4];
        int n = 0, cx, cy;
        const vt_cell *row;

        Shadow_Close();
        s.len = 0; s.calls = 0;
        assert(!Shadow_DisplayOpened(cp437 ? ROUTE_IBMCON : ROUTE_CONSOLE, 80, 25, TRUE, SinkWrite, &s));
        Shadow_Feed((const UBYTE *)art, (long)sizeof(art) - 1);
        assert(Shadow_DisplayOpened(cp437 ? ROUTE_IBMCON : ROUTE_CONSOLE, 80, 25, TRUE, SinkWrite, &s));
        console = Shadow_NewTerm(80, 25, cp437);        /* the new unit, fed the replay... */
        vt_write(console, (const vt_u8 *)s.buf, s.len);
        vt_write(console, (const vt_u8 *)"X", 1);        /* ...then the BBS's next text */
        vt_cursor(console, &cx, &cy);
        row = vt_row(console, cy, &n);
        assert(cx == 4 && n > 3);
        Shadow_Cell(console, &row[3], cp437, x);
        assert(x[0] == 'X' && x[1] == 3 && x[2] == 4 && (x[3] & 0x10));  /* bold yellow on blue */
        vt_free(console);
    }
}

/* Built-in, then ibmcon (x2-copper-a1200-fix.md, Evidence step 3): the new
 * unit showed nothing coloured until the host sent the page again, because
 * the shadow is freed while the built-in renderer is up. The built-in
 * engine's screen is handed over and replayed; nothing goes to the BBS. */
static long builtinReplies;

static void BuiltinReply(void *user, const vt_u8 *buf, long len)
{
    builtinReplies += len;
}

static void test_switching_built_in_to_ibmcon_replays_the_coloured_screen(void)
{
    static struct Sink s;
    vt_callbacks cb;
    vt_term *builtin, *shown;

    memset(&cb, 0, sizeof(cb));
    cb.reply = BuiltinReply;
    builtin = vt_new(80, 25, 200, &cb, NULL);      /* the built-in engine: scrollback, replies to the BBS */
    assert(builtin);
    vt_set_personality(builtin, VT_PCANSI);
    vt_write(builtin, (const vt_u8 *)fixture, (long)sizeof(fixture) - 1);
    builtinReplies = 0;

    Shadow_Close();
    assert(!Shadow_DisplayOpened(ROUTE_BUILTIN, 80, 25, TRUE, SinkWrite, &s) && !Shadow_Term());
    assert(Shadow_Adopt(builtin, TRUE, TRUE));            /* OpenDisplay, before VtClose */
    s.len = 0; s.calls = 0;
    assert(Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, TRUE, SinkWrite, &s));
    assert(builtinReplies == 0);
    shown = Replayed(&s, TRUE, 80, 25);
    assert_same_screen(builtin, shown, TRUE);
    vt_free(shown);
    vt_free(builtin);
    Shadow_Close();
}

/* ibmcon (or console.device), then Built-in, then back: the page was empty in
 * Built-in and stayed empty after it, because the shadow was freed without its
 * screen going to the new built-in engine. */
static void test_switching_to_built_in_and_back_keeps_the_page(void)
{
    static struct Sink s;
    int k;

    for (k = 0; k < 2; k++)
    {
        BOOL cp437 = k == 0;
        enum RendererRoute route = cp437 ? ROUTE_IBMCON : ROUTE_CONSOLE;
        vt_callbacks cb;
        vt_term *builtin, *shown, *ref = Shadow_NewTerm(80, 25, cp437);
        static const char off[] = "\033[?7l";       /* round_trip: console.device wraps at once */

        memset(&cb, 0, sizeof(cb));
        cb.reply = BuiltinReply;
        Shadow_Close();
        Shadow_DisplayOpened(route, 80, 25, TRUE, SinkWrite, &s);
        Shadow_Feed((const UBYTE *)off, (long)sizeof(off) - 1);
        Shadow_Feed((const UBYTE *)fixture, (long)sizeof(fixture) - 1);
        vt_write(ref, (const vt_u8 *)off, (long)sizeof(off) - 1);
        vt_write(ref, (const vt_u8 *)fixture, (long)sizeof(fixture) - 1);

        builtin = vt_new(80, 25, 200, &cb, NULL);
        vt_set_personality(builtin, VT_PCANSI);
        if (!cp437)
        {                                           /* VtTakeShadow, a Latin-1 site and an Amiga font: */
            vt_set_personality(builtin, VT_XTERM);  /* a BBS site (pcansi) is always read as CP437 */
            vt_set_charset(builtin, VT_CS_LATIN1);
        }
        builtinReplies = 0;
        assert(Shadow_HandOver(builtin));           /* VtOpen, before the shadow goes */
        assert(!Shadow_DisplayOpened(ROUTE_BUILTIN, 80, 25, TRUE, SinkWrite, &s));
        assert(!Shadow_Term() && builtinReplies == 0);
        assert_same_screen(ref, builtin, cp437);

        assert(Shadow_Adopt(builtin, cp437, cp437));       /* and back */
        s.len = 0; s.calls = 0;
        assert(Shadow_DisplayOpened(route, 80, 25, TRUE, SinkWrite, &s));
        shown = Replayed(&s, cp437, 80, 25);
        assert_same_screen(ref, shown, cp437);
        vt_free(shown);

        Shadow_Close();                             /* a first start: nothing to take */
        assert(!Shadow_HandOver(builtin));
        Shadow_DisplayOpened(route, 80, 25, TRUE, SinkWrite, &s);
        assert(!Shadow_HandOver(builtin));          /* an empty screen: the welcome text shows */
        Shadow_Close();
        vt_free(builtin);
        vt_free(ref);
    }
}

/* A CP437 page to console.device, from Built-in and from ibmcon: it gets the
 * bytes the host sent, whose glyphs the font has. The page's 0x80-0x9F are
 * control codes there (0x84, 0x85, 0x8D move the cursor): '?' instead. */
static void test_a_cp437_page_moves_to_console_device_as_its_bytes(void)
{
    static struct Sink s;
    static const char page[] = "\033[2J\033[H\xb0\xb1\xb2\xdb\xc9\xcd\xbb\xe1|\x84\x85\x8d" "end\r\nnext";
    static const char want[] = "\xb0\xb1\xb2\xdb\xc9\xcd\xbb\xe1|???end";
    int k, x;

    for (k = 0; k < 2; k++)
    {
        vt_term *shown;

        Shadow_Close();
        if (k == 0)
        {
            vt_term *builtin = Fed(TRUE, page, (long)sizeof(page) - 1);

            assert(Shadow_Adopt(builtin, TRUE, FALSE));
            vt_free(builtin);
        }
        else
        {
            Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, TRUE, SinkWrite, &s);
            Shadow_Feed((const UBYTE *)page, (long)sizeof(page) - 1);
        }
        s.len = 0; s.calls = 0;
        assert(Shadow_DisplayOpened(ROUTE_CONSOLE, 80, 25, TRUE, SinkWrite, &s));
        shown = Replayed(&s, FALSE, 80, 25);
        for (x = 0; x < (int)sizeof(want) - 1; x++)
        {
            UBYTE got = CellChar(shown, x, 0, FALSE);

            if (got != (UBYTE)want[x])
            {
                fprintf(stderr, "cp437 page, way %d, column %d: %02x, not %02x\n", k, x, got, (UBYTE)want[x]);
                assert(0);
            }
        }
        assert(CellChar(shown, 0, 1, FALSE) == 'n');
        vt_free(shown);
        Shadow_Close();
    }
}

/* Terminal > iCE Colours in ibmcon.device: the unit starts with iCE off and
 * fixes a cell's background when it draws it, so the mode goes first, on a new
 * page and before a replay, and a menu pick draws the blinking rows again. */
static void test_the_ice_colours_setting_reaches_ibmcon(void)
{
    static struct Sink s;
    static const char page[] = "\033[2J\033[1;1Hplain\033[3;1H\033[5;44mBLINK\033[0m\033[4;1H\033[104mBRIGHT\033[0m"
                               "\033[5;1H\033[38;5;196mred\033[0m\033[7;9H\033[33m";
    vt_term *ref = Fed(TRUE, page, (long)sizeof(page) - 1), *shown;
    int ice;

    for (ice = 0; ice < 2; ice++)
    {
        const char *mode = ice ? "\033[?33h" : "\033[?33l";

        Shadow_Close();
        s.len = 0;
        assert(!Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, (BOOL)ice, FeedBack, &s));  /* the saved setting */
        assert(s.len == 6 && !memcmp(s.buf, mode, 6));
        Shadow_Feed((const UBYTE *)page, (long)sizeof(page) - 1);
        s.len = 0;
        assert(Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, (BOOL)ice, FeedBack, &s));   /* a reopen */
        assert(s.len > 6 && !memcmp(s.buf, mode, 6));
        /* The menu: the mode, then rows 3 and 4 over the page, nothing cleared. */
        s.len = 0;
        Shadow_SetIce((BOOL)ice, FeedBack, &s);
        assert(s.len > 6 && !memcmp(s.buf, mode, 6));
        s.buf[s.len] = 0;
        assert(strstr(s.buf, "BLINK") && strstr(s.buf, "BRIGHT") && !strstr(s.buf, "plain") && !strstr(s.buf, "red")
               && !strstr(s.buf, "\033[J"));
        shown = Fed(TRUE, page, (long)sizeof(page) - 1);
        vt_write(shown, (const vt_u8 *)s.buf, s.len);
        vt_write(shown, (const vt_u8 *)"X", 1);
        vt_write(ref, (const vt_u8 *)"\033[7;9HX", 7);
        {
            int x, y, n = 0, m = 0;

            for (y = 0; y < 25; y++)
            {
                const vt_cell *a = vt_row(ref, y, &n), *b = vt_row(shown, y, &m);

                for (x = 0; x < n && x < m; x++)
                {
                    UBYTE ca[4], cb[4];

                    Shadow_Cell(ref, &a[x], TRUE, ca);
                    Shadow_Cell(shown, &b[x], TRUE, cb);
                    /* a bright background comes back as blink on the dark one: the same to iCE */
                    assert(ca[0] == cb[0] && ca[1] == cb[1] && (ca[2] & 7) == (cb[2] & 7));
                }
            }
        }
        vt_free(shown);
    }
    /* A page without blink: only the mode. No page at all: the same. */
    Shadow_Close();
    Shadow_DisplayOpened(ROUTE_IBMCON, 80, 25, TRUE, SinkWrite, &s);
    Shadow_Feed((const UBYTE *)"hello", 5);
    s.len = 0;
    Shadow_SetIce(FALSE, SinkWrite, &s);
    assert(s.len == 6 && !memcmp(s.buf, "\033[?33l", 6));
    /* console.device, Built-in and XEM have no such mode: nothing is sent. */
    Shadow_Close();
    s.calls = 0;
    Shadow_DisplayOpened(ROUTE_CONSOLE, 80, 25, TRUE, SinkWrite, &s);
    Shadow_DisplayOpened(ROUTE_BUILTIN, 80, 25, TRUE, SinkWrite, &s);
    Shadow_DisplayOpened(ROUTE_XEM, 80, 25, TRUE, SinkWrite, &s);
    Shadow_DisplayOpened(ROUTE_NONE, 80, 25, TRUE, SinkWrite, &s);
    assert(s.calls == 0);
    vt_free(ref);
}

int main(void)
{
    test_the_ice_colours_setting_reaches_ibmcon();
    test_a_cp437_page_moves_to_console_device_as_its_bytes();
    test_switching_to_built_in_and_back_keeps_the_page();
    test_switching_built_in_to_ibmcon_replays_the_coloured_screen();
    test_the_replayed_screen_matches_cell_for_cell_ibmcon();
    test_the_replayed_screen_matches_cell_for_cell_console_device();
    test_an_empty_screen_replays_nothing();
    test_a_display_reopen_on_a_console_renderer_replays_the_screen();
    test_a_reopen_in_another_display_mode_replays_nothing();
    test_switching_to_built_in_frees_the_shadow_and_replays_nothing();
    test_ibmcon_to_console_device_carries_the_screen_over();
    test_a_new_grid_size_resizes_before_the_replay();
    test_the_replay_ends_with_the_pen_the_bbs_last_set();
    measure_feed_cost();
    printf("vtshadow: all assertions passed\n");
    return 0;
}
