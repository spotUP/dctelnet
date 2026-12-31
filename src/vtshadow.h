/* src/vtshadow.h -- the screen of the console renderers, kept over a display
 * reopen. Pure, unit-tested on the host (tests/test_vtshadow.c).
 *
 * console.device and ibmcon.device keep their characters in the console
 * unit, which belongs to the window: CloseDisplay() closes the unit with it
 * and OpenDisplay() (Tool Bar, Title Bar, Full-screen, iconify, a font
 * change) opens an empty one. While one of them is the renderer, every byte
 * ConWrite() hands it also goes into a hidden vtcon engine sized to the
 * terminal grid, scrollback 0, in the matching dialect (console.device: the
 * engine's amiga personality, Latin-1; ibmcon.device: pcansi, CP437). After
 * the new unit opens, the engine's cells go back to the console as ANSI
 * (Ansi_ScreenRow, the Save Screen writer), the cursor last.
 *
 * The built-in renderer keeps its own engine (vtbuiltin.c) and has no
 * shadow: the screen moves over on a switch (Shadow_Adopt, Shadow_HandOver).
 * XEM has none either. */
#ifndef VTSHADOW_H
#define VTSHADOW_H

#include <exec/types.h>
#include "renderer.h"
#include "vtengine.h"

typedef void (*ShadowWriteFn)(void *user, const char *data, long len);

/* The bytes a console renderer got (ConWrite, before the console.device
 * colour swap): into the shadow engine. Nothing without one, or while
 * Shadow_DisplayOpened replays. */
void Shadow_Feed(const UBYTE *data, long len);

/* A display (re)opened on `route` with a cols x rows grid. Built-in and XEM
 * free the shadow. console.device / ibmcon.device: the first time, an empty
 * engine; then it is resized to the grid (vtcon's vt_resize: the rows from
 * the cursor's up are kept) and, when it holds any text, replayed through
 * write. Switching between the two console renderers carries the screen
 * into an engine of the new dialect. ibmcon.device gets the iCE Colours
 * setting (CSI ?33) first, console.device has no such mode. Returns TRUE when
 * it replayed. */
BOOL Shadow_DisplayOpened(enum RendererRoute route, int cols, int rows, BOOL ice,
                          ShadowWriteFn write, void *user);

/* iCE Colours changed while ibmcon.device is open: CSI ?33, then the rows with
 * blinking or bright background cells again (ibmcon.device fixes a cell's
 * background when it draws it), the other rows as they are. */
void Shadow_SetIce(BOOL ice, ShadowWriteFn write, void *user);

/* The program ends: the engine goes. */
/* The built-in renderer is left for a console renderer: its engine's screen
 * (cells and cursor) becomes the shadow in that renderer's dialect (cp437:
 * ibmcon), so the next Shadow_DisplayOpened() replays it. src is only read: no probe, whose
 * reply would reach the BBS, is written to it. srcCp437: src draws its
 * characters with a CP437 font, so they go over as CP437 bytes, else Latin-1. */
BOOL Shadow_Adopt(vt_term *src, BOOL srcCp437, BOOL cp437);

/* The other way: a console renderer is left for the built-in one. The shadow's
 * screen (cells, cursor, pen) is drawn into dst, the new built-in engine,
 * before Shadow_DisplayOpened(ROUTE_BUILTIN) frees the shadow. dst's character
 * set must read the shadow's bytes as the font shows them. FALSE when there is
 * no shadow or nothing on it. */
BOOL Shadow_HandOver(vt_term *dst);

void Shadow_Close(void);

/* A shadow engine: cols x rows, no scrollback, the amiga (console.device) or
 * pcansi (ibmcon, cp437) personality, music off, replies dropped. */
vt_term *Shadow_NewTerm(int cols, int rows, BOOL cp437);

/* The live engine, NULL without one. */
vt_term *Shadow_Term(void);

/* t's screen as an escape stream that draws it on an empty console: wrap off,
 * home, clear, each row that shows something at its row (Ansi_ScreenRow, no
 * CR LF), attributes reset, the cursor at its place, wrap as t has it. cp437:
 * the characters go out as CP437 bytes (pcansi), else Latin-1. Calls write
 * once a row (and for the head and tail). Returns the bytes written; 0 when
 * out of memory or the screen is empty. */
long Shadow_Serialize(vt_term *t, BOOL cp437, ShadowWriteFn write, void *user);

/* One engine cell as an ibmcon READTEXT cell (char, fg, bg, flags), the form
 * Ansi_ScreenRow writes: what the replay keeps of a cell. */
void Shadow_Cell(const vt_term *t, const vt_cell *c, BOOL cp437, UBYTE out[4]);

#endif
