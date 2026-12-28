/* The text console: a VT-52 with the Atari's additions, as the Compendium describes it under Bconout. What is on the
 * screen is kept here as characters; a back end (struct textsurf) draws them.
 *
 * It starts without line wrap and with the cursor hidden. Control characters it has no use for do nothing. */
#include <tos/sound.h>
#include <tos/console.h>

#define MAXCOLS 160
#define MAXROWS 100

struct cell { UBYTE ch, fg, bg; };

static const struct textsurf *out;
static struct cell grid[MAXROWS][MAXCOLS];
static int cols, rows;
static struct { int x, y; } at, kept;           /* the cursor; where ESC j left it */
static bool have_kept, wrap, inverse;
static UBYTE ink, paper;
static bool wanted, lit;                        /* the cursor is switched on; it is on the screen now */
static int ticks;
static UBYTE command, row;                      /* inside a sequence: its letter so far (27 before it); ESC Y's first byte */

/* ---- drawing -------------------------------------------------------------------------------- */

static void light(bool on)
{
	if (lit != on) {
		lit = on;
		out->cursor(at.x, at.y, on);
	}
}

static void set(int x, int y, struct cell c)
{
	grid[y][x] = c;
	out->draw(x, y, c.ch, c.fg, c.bg);
}

static void blank(int x0, int x1, int y)        /* from x0 to before x1 */
{
	for (int x = x0; x < x1; x++)
		set(x, y, (struct cell){ ' ', ink, paper });
}

static void blank_rows(int y0, int y1)
{
	for (int y = y0; y < y1; y++)
		blank(0, cols, y);
}

/* The rows from top on move by one, up or down; an empty one comes in. */
static void scroll(int top, bool up)
{
	int last = rows - 1, step = up ? 1 : -1;
	for (int y = up ? top : last; y != (up ? last : top); y += step)
		for (int x = 0; x < cols; x++)
			grid[y][x] = grid[y + step][x];
	if (!out->scroll || !out->scroll(top, last, step))
		for (int y = top; y <= last; y++)
			for (int x = 0; x < cols; x++)
				set(x, y, grid[y][x]);
	blank(0, cols, up ? last : top);
}

/* ---- what the characters do ------------------------------------------------------------------- */

static int within(int v, int n) { return v < 0 ? 0 : v < n ? v : n - 1; }

static void go(int x, int y)
{
	at.x = within(x, cols);
	at.y = within(y, rows);
}

static void down(void)
{
	if (at.y < rows - 1)
		at.y++;
	else
		scroll(0, true);
}

static void print(int c)
{
	set(at.x, at.y, (struct cell){ (UBYTE)c, inverse ? paper : ink, inverse ? ink : paper });
	if (at.x < cols - 1)
		at.x++;
	else if (wrap) {
		at.x = 0;
		down();
	}
}

static void control(int c)
{
	switch (c) {
	case 7: (out->bell ? out->bell : snd_bell)(); break;
	case 8: go(at.x - 1, at.y); break;
	case 9: go((at.x | 7) + 1, at.y); break;
	case 10: case 11: case 12: down(); break;
	case 13: at.x = 0; break;
	case 27: command = 27; break;
	}
}

static void escape(int c)
{
	command = 0;
	switch (c) {
	/* the cursor */
	case 'A': go(at.x, at.y - 1); break;
	case 'B': go(at.x, at.y + 1); break;
	case 'C': go(at.x + 1, at.y); break;
	case 'D': go(at.x - 1, at.y); break;
	case 'H': go(0, 0); break;
	case 'I':
		if (at.y)
			at.y--;
		else
			scroll(0, false);
		break;
	case 'e': wanted = true; ticks = 0; break;
	case 'f': wanted = false; break;
	case 'j': kept.x = at.x; kept.y = at.y; have_kept = true; break;
	case 'k':
		go(have_kept ? kept.x : 0, have_kept ? kept.y : 0);
		have_kept = false;
		break;
	/* clearing: all; from here on; to the end of the line; up to here; the line; the line up to here */
	case 'E': go(0, 0); blank_rows(0, rows); break;
	case 'J': blank(at.x, cols, at.y); blank_rows(at.y + 1, rows); break;
	case 'K': blank(at.x, cols, at.y); break;
	case 'd': blank_rows(0, at.y); blank(0, at.x + 1, at.y); break;
	case 'l': blank(0, cols, at.y); at.x = 0; break;
	case 'o': blank(0, at.x + 1, at.y); break;
	/* a line in, a line out */
	case 'L': scroll(at.y, false); at.x = 0; break;
	case 'M': scroll(at.y, true); at.x = 0; break;
	/* how it writes */
	case 'p': inverse = true; break;
	case 'q': inverse = false; break;
	case 'v': wrap = true; break;
	case 'w': wrap = false; break;
	/* more to come: a place, a colour */
	case 'Y': case 'b': case 'c': command = (UBYTE)c; break;
	}
}

static void argument(int c)
{
	UBYTE k = command;
	command = 0;
	switch (k) {
	case 'b': ink = c & 15; break;
	case 'c': paper = c & 15; break;
	case 'Y': row = (UBYTE)c; command = 'y'; break;
	case 'y': go(c < 32 ? cols : c - 32, row < 32 ? rows : row - 32); break;        /* past the edge is at the edge */
	}
}

/* ---- the calls ----------------------------------------------------------------------------------- */

void vt52_putc(int c)
{
	if (!out)
		return;
	c &= 0xFF;
	light(false);
	if (command == 27)
		escape(c);
	else if (command)
		argument(c);
	else if (c < 32)
		control(c);
	else
		print(c);
	light(wanted);
}

void vt52_rawc(int c)
{
	if (!out)
		return;
	light(false);
	print(c & 0xFF);
	light(wanted);
}

void vt52_blink(void)
{
	if (!out || !wanted || ++ticks < 25)
		return;
	ticks = 0;
	light(!lit);
}

void vt52_init(const struct textsurf *s)
{
	out = s;
	cols = s->cols < MAXCOLS ? s->cols : MAXCOLS;
	rows = s->rows < MAXROWS ? s->rows : MAXROWS;
	have_kept = wrap = inverse = wanted = lit = false;
	ink = 15;
	paper = 0;
	command = 0;
	go(0, 0);
	blank_rows(0, rows);
	out->cursor(0, 0, false);
}

UBYTE vt52_peek(int x, int y) { return x >= 0 && x < cols && y >= 0 && y < rows ? grid[y][x].ch : 0; }

void vt52_where(int *x, int *y, int *c, int *r)
{
	*x = at.x;
	*y = at.y;
	*c = cols;
	*r = rows;
}
