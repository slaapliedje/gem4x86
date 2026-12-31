/*
 * The PC's BIOS and the chips a program may ask itself: video (text modes),
 * keyboard, timer, clock, mouse. The ROM holds, for each interrupt, a hlt
 * that brings the program here (rundos.c) and an iret.
 */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include "../include/tos/joy.h"
#include "rundos.h"

#define VIDEO 0xB8000u
#define ROMFONT 0xC0100u                /* the three fonts, as in fonts[] */

int console = 1;
void mouse_mode(int m);
static void mouse_show(void);
static u16 mirror[80 * 25];             /* what tty() has put on the screen: other changes are the program's own */

/* ---- the text screen --------------------------------------------------------- */

static u32 page_at(u32 p) { return VIDEO + (p & 7) * M16(0x44C); }
static u32 rows(void) { return M8(0x484) + 1u; }

void go_full(void)
{
	if (console) {
		console = 0;
		screen_open();
	}
}

static void put16(u32 a, u16 v)
{
	M16(a) = v;
	if (console && a >= VIDEO && a < VIDEO + sizeof mirror)
		mirror[(a - VIDEO) / 2] = v;
}

static void scroll(u32 page, int n, u8 attr, int x0, int y0, int x1, int y1)   /* n > 0: up */
{
	u32 b = page_at(page), w = M16(0x44A);
	if (x1 >= (int)w) x1 = (int)w - 1;
	if (y1 >= (int)rows()) y1 = (int)rows() - 1;
	int h = y1 - y0 + 1, m = n < 0 ? -n : n;
	if (h <= 0 || x1 < x0)
		return;
	if (!m || m > h)
		m = h;
	for (int i = 0; i < h; i++) {
		int y = n >= 0 ? y0 + i : y1 - i, from = n >= 0 ? y + m : y - m;
		for (int x = x0; x <= x1; x++)
			put16(b + 2 * ((u32)y * w + (u32)x),
			      i < h - m ? M16(b + 2 * ((u32)from * w + (u32)x)) : (u16)(attr << 8 | ' '));
	}
}

static void tty_page(u8 c, u32 page)
{
	u32 pos = 0x450 + 2 * (page & 7), x = M8(pos), y = M8(pos + 1), w = M16(0x44A);
	if (!w || w > 132)                      /* a program that writes through null pointers changes these */
		M16(0x44A) = (u16)(w = 80);
	if (x >= w) x = 0;
	if (y >= rows()) y = rows() - 1;
	switch (c) {
	case 7: (void)Bconout(2, 7); return;
	case 8: if (x) x--; break;
	case 10: y++; break;
	case 13: x = 0; break;
	default: {
		u32 a = page_at(page) + 2 * (y * w + x);
		put16(a, (u16)((M16(a) & 0xFF00) | c));
		if (++x >= w) {
			x = 0;
			y++;
		}
	}
	}
	if (y >= rows()) {
		y = rows() - 1;
		scroll(page, 1, M8(page_at(page) + 2 * (y * w) + 1), 0, 0, (int)w - 1, (int)y);
	}
	M8(pos) = (u8)x;
	M8(pos + 1) = (u8)y;
}

void tty(u8 c)
{
	if (hw) {
		if (c == 7)
			(void)Bconout(2, 7);
		else
			call_bios(0x0E00u | c, (u32)M8(0x462) << 8 | 7, 0, 0);
		return;
	}
	if (console && c != 7)
		(void)Bconout(2, c);
	tty_page(c, M8(0x462));
}

static void set_mode(int m)
{
	int keep = m & 0x80;
	m &= 0x7F;
	if (m > 3 && m != 7) {
		trouble("wants graphics mode %02x; only text works yet", m);
		quit(255);
	}
	go_full();
	M8(0x449) = (u8)m;
	M16(0x44A) = 80;                        /* 40 columns are not done: the program sees 80 */
	M16(0x44C) = 0x1000;
	M16(0x44E) = 0;
	memset(mem + 0x450, 0, 16);
	M16(0x460) = 0x0D0E;
	M8(0x462) = 0;
	M16(0x463) = 0x3D4;
	M8(0x484) = 24;
	M16(0x485) = 16;
	if (!keep)
		for (u32 a = VIDEO; a < VIDEO + 0x8000; a += 2)
			M16(a) = 0x0720;
}

static void load_font(int h)
{
	M8(0x484) = (u8)(400 / h - 1);
	M16(0x485) = (u16)h;
	M16(0x460) = h == 8 ? 0x0607 : 0x0D0E;
	if (h != 16)
		M16(0x44C) = (u16)(((80 * 2 * rows()) + 0xFF) & 0xFF00);
	else
		M16(0x44C) = 0x1000;
}

/* Go on in the card's own BIOS: it returns to the caller itself. */
static int to_card(void)
{
	if (AH == 0)
		mouse_mode((int)AL & 0x7F);
	cpu.cs = bios10 >> 16;
	cpu.eip = bios10 & 0xFFFF;
	return STAY;
}

static int video(void)
{
	if (hw)
		return to_card();
	u32 page = BH & 7, pos = 0x450 + 2 * page, w = M16(0x44A);
	u32 at = page_at(page) + 2 * (M8(pos + 1) * w + M8(pos));
	u32 fn = AH;
	if (fn != 0x0E && fn != 0x0F && fn != 0x03 && fn != 0x08 && fn != 0x12 && fn != 0x1A && fn != 0x11 && fn != 0x00 &&
	    (fn < 0x1B ? fn != 0x10 : hw_can()))
		go_full();
	if (fn == 0 && hw_can())
		go_full();
	if (hw)
		return to_card();
	if (soft_vga && vga_video())
		return DONE;
	switch (fn) {
	case 0x00: set_mode((int)AL); break;
	case 0x01: M16(0x460) = (u16)CX; break;
	case 0x02: M16(pos) = (u16)DX; break;
	case 0x03: SET16(cpu.ecx, M16(0x460)); SET16(cpu.edx, M16(pos)); break;
	case 0x05:
		M8(0x462) = (u8)(AL & 7);
		M16(0x44E) = (u16)((AL & 7) * M16(0x44C));
		break;
	case 0x06: scroll(M8(0x462), (int)AL, (u8)BH, (int)CL, (int)CH, (int)DL, (int)DH); break;
	case 0x07: scroll(M8(0x462), AL ? -(int)AL : 0, (u8)BH, (int)CL, (int)CH, (int)DL, (int)DH); break;
	case 0x08: SETAX(M16(at)); break;
	case 0x09:
	case 0x0A:
		for (u32 i = 0; i < CX && at < VIDEO + 0x7FFF; i++, at += 2)
			put16(at, (u16)(fn == 9 ? BL << 8 | AL : (M16(at) & 0xFF00) | AL));
		break;
	case 0x0E:
		if (page == M8(0x462)) tty((u8)AL);
		else tty_page((u8)AL, page);
		break;
	case 0x0F: SETAX(M16(0x44A) << 8 | M8(0x449)); SETH(cpu.ebx, M8(0x462)); break;
	case 0x11:
		switch (AL) {
		case 0x01: case 0x11: go_full(); load_font(14); break;
		case 0x02: case 0x12: go_full(); load_font(8); break;
		case 0x04: case 0x14: go_full(); load_font(16); break;
		case 0x30: {
			static const u16 where[8] = { 0, 0, 2048, 0, 1024, 2048, 5632, 5632 };
			if (BH < 2) {                   /* the vectors 1F and 43 */
				u32 v = BH ? 0x43 * 4 : 0x1F * 4;
				SET16(cpu.ebp, M16(v));
				cpu.es = M16(v + 2);
			} else {
				cpu.es = 0xC000;
				SET16(cpu.ebp, 0x100 + where[BH & 7]);
			}
			SET16(cpu.ecx, M16(0x485));
			SETL(cpu.edx, M8(0x484));
			break;
		}
		}
		break;
	case 0x12:
		if (BL == 0x10) {
			SET16(cpu.ebx, 3);              /* colour, 256 KB */
			SET16(cpu.ecx, 9);
		} else if (BL >= 0x30 && BL <= 0x36)
			SETAL(0x12);
		break;
	case 0x13: {
		u32 save = M16(pos), attr = BL, a = LIN(cpu.es, BP);
		M16(pos) = (u16)DX;
		for (u32 i = 0; i < CX; i++) {
			u8 c = M8(a++);
			if (AL & 2)
				attr = M8(a++);
			if (c >= 32 || (c != 7 && c != 8 && c != 10 && c != 13))
				put16(page_at(page) + 2 * (M8(pos + 1) * w + M8(pos)), (u16)(attr << 8 | c));
			tty_page(c, page);
		}
		if (!(AL & 1))
			M16(pos) = (u16)save;
		break;
	}
	case 0x1A:
		if (!AL) {
			SETAL(0x1A);
			SET16(cpu.ebx, 0x0008);         /* VGA, colour */
		}
		break;
	}
	return DONE;
}

/* ---- the keyboard -------------------------------------------------------------------- */

static u8 kbd_data;                     /* port 60h */
static int kbd_full;
static u8 kbd_say[8];                   /* what the keyboard or its controller answers, before the next key */
static int kbd_told, kbd_said;           /* its interrupt was raised for the first of them; the last thing read was one: this */
static int kbd_nsay, kbd_want;          /* kbd_want: what the next byte to port 60h belongs to: a keyboard's command, or 1: the controller */

static u32 kbd_heard(void)              /* the first of them is taken */
{
	kbd_said = 0x100 | kbd_say[0];
	kbd_told = 0;
	kbd_nsay--;
	for (int i = 0; i < kbd_nsay; i++) kbd_say[i] = kbd_say[i + 1];
	return kbd_said & 0xFF;
}

static void kbd_answer(int n, u32 a, u32 b, u32 c)
{
	u32 v[3] = { a, b, c };
	for (int i = 0; i < n && kbd_nsay < 8; i++) kbd_say[kbd_nsay++] = (u8)v[i];
}

/* A byte for the keyboard. Programs with a driver of their own set its lights and wait for each FAh (Allegro: ten times
 * over, a hundred thousand reads of port 64h, when none comes). */
static void kbd_command(u32 v)
{
	int w = kbd_want;
	kbd_want = 0;
	if (w == 1) return;                     /* the controller's settings */
	if (w) {                                /* the lights, the rate, the set of codes */
		if (w == 0xF0 && !v) kbd_answer(2, 0xFA, 2, 0);
		else kbd_answer(1, 0xFA, 0, 0);
		return;
	}
	switch (v) {
	case 0xED: case 0xF3: case 0xF0: kbd_want = (int)v; kbd_answer(1, 0xFA, 0, 0); break;
	case 0xEE: kbd_answer(1, 0xEE, 0, 0); break;
	case 0xF2: kbd_answer(3, 0xFA, 0xAB, 0x41); break;      /* (translated, as everything else) */
	case 0xFF: kbd_nsay = 0; kbd_answer(2, 0xFA, 0xAA, 0); break;
	case 0xF4: case 0xF5: case 0xF6: kbd_answer(1, 0xFA, 0, 0); break;
	default: kbd_answer(1, 0xFE, 0, 0);
	}
}

static void kbd_controller(u32 v)
{
	kbd_want = 0;
	switch (v) {
	case 0x20: kbd_answer(1, 0x45, 0, 0); break;
	case 0xAA: kbd_answer(1, 0x55, 0, 0); break;
	case 0xAB: kbd_answer(1, 0, 0, 0); break;
	case 0xD0: kbd_answer(1, 0xDF, 0, 0); break;
	case 0x60: case 0xD1: case 0xD2: case 0xD3: case 0xD4: kbd_want = 1; break;
	}
}
static u32 in_service, mask;            /* the interrupt controller */

static const char plain[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char shifted[] = "\0\033!@#$%^&*()_+\b\0QWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";

int key_get(int take)
{
	u32 h = M16(0x41A);
	if (h == M16(0x41C))
		return -1;
	int k = M16(0x400 + h);
	if (take) {
		h += 2;
		M16(0x41A) = (u16)(h >= M16(0x482) ? M16(0x480) : h);
	}
	return k;
}

static void key_put(u32 k)
{
	u32 t = M16(0x41C), n = t + 2;
	if (n >= M16(0x482))
		n = M16(0x480);
	if (n == M16(0x41A)) {
		(void)Bconout(2, 7);
		return;
	}
	M16(0x400 + t) = (u16)k;
	M16(0x41C) = (u16)n;
}

/* a key's code from the grey keys' tables: plain, ctrl, alt */
static u32 grey(u32 c, u32 sh, int ext)
{
	static const u8 ctl[13] = { 0x77, 0x8D, 0x84, 0x8E, 0x73, 0x8F, 0x74, 0x90, 0x75, 0x91, 0x76, 0x92, 0x93 };
	if (sh & 8)
		return ext ? (c + 0x50) << 8 : 0;
	if (sh & 4)
		return (u32)ctl[c - 0x47] << 8 | (ext ? 0xE0 : 0);
	return c << 8 | (ext ? 0xE0 : 0);
}

static void key_down(u32 c, int ext)
{
	u32 sh = M8(0x417), up = sh & 3, k = 0;
	if (c >= 0x3B && c <= 0x44)
		k = (sh & 8 ? c + 0x2D : sh & 4 ? c + 0x23 : up ? c + 0x19 : c) << 8;
	else if (c == 0x57 || c == 0x58)
		k = (c - 0x57 + (sh & 8 ? 0x8B : sh & 4 ? 0x89 : up ? 0x87 : 0x85)) << 8;
	else if (ext && c == 0x1C)
		k = sh & 8 ? 0xA600 : sh & 4 ? 0xE00A : 0xE00D;
	else if (ext && c == 0x35)
		k = sh & 8 ? 0xA400 : sh & 4 ? 0x9500 : 0xE02F;
	else if (c == 0x4A || c == 0x4E)
		k = sh & 8 ? c << 8 : c << 8 | (c == 0x4A ? '-' : '+');
	else if (c >= 0x47 && c <= 0x53) {
		if (!ext && !(sh & 0xC) && ((sh >> 5 & 1) ^ (up != 0)))
			k = c << 8 | (u8)"789-456+1230."[c - 0x47];
		else if (c == 0x4C && !(sh & 0xC))
			k = 0x4C00;
		else
			k = grey(c, sh, ext);
	} else if (c < sizeof plain - 1) {
		u8 a = (u8)plain[c];
		if (sh & 8) {
			if (c >= 2 && c <= 0x0D) k = (c + 0x76) << 8;
			else if (a == ' ') k = 0x3920;
			else k = c << 8;
		} else if (sh & 4) {
			if (a >= 'a' && a <= 'z') k = c << 8 | (a & 0x1Fu);
			else switch (c) {
			case 0x03: k = 0x0300; break;
			case 0x07: k = 0x071E; break;
			case 0x0C: k = 0x0C1F; break;
			case 0x0E: k = 0x0E7F; break;
			case 0x0F: k = 0x9400; break;
			case 0x1A: k = 0x1A1B; break;
			case 0x1B: k = 0x1B1D; break;
			case 0x1C: k = 0x1C0A; break;
			case 0x2B: k = 0x2B1C; break;
			case 0x37: k = 0x9600; break;
			case 0x01: k = 0x011B; break;
			case 0x39: k = 0x3920; break;
			default: return;
			}
		} else {
			if ((up != 0) ^ (a >= 'a' && a <= 'z' && (sh & 0x40)))
				a = (u8)shifted[c];
			k = c << 8 | a;
		}
	}
	if (k)
		key_put(k);
}

static void key_service(void)           /* INT 9 */
{
	static int prefix;
	u32 c = kbd_data & 0x7F;
	int rel = kbd_data & 0x80, ext = prefix;
	u8 bit = 0;
	if (kbd_nsay || kbd_said) {             /* an answer, no key */
		if (kbd_nsay)
			kbd_heard();
		in_service &= ~2u;
		return;
	}
	kbd_full = 0;
	in_service &= ~2u;
	if (kbd_data == 0xE0) {
		prefix = 1;
		return;
	}
	prefix = 0;
	switch (c) {
	case 0x2A: if (ext) return; bit = 2; break;
	case 0x36: if (ext) return; bit = 1; break;
	case 0x1D: bit = 4; break;
	case 0x38: bit = 8; break;
	case 0x3A: if (!rel) M8(0x417) ^= 0x40; return;
	case 0x45: if (!rel) M8(0x417) ^= 0x20; return;
	case 0x46: if (!rel) M8(0x417) ^= 0x10; return;
	}
	if (bit) {
		if (rel) M8(0x417) &= (u8)~bit;
		else M8(0x417) |= bit;
		if (bit >= 4) {
			u8 which = ext ? (u8)(bit) : (u8)(bit >> 2);   /* 418: left ctrl, alt; 496: right ones */
			u32 a = ext ? 0x496 : 0x418;
			if (rel) M8(a) &= (u8)~which;
			else M8(a) |= which;
		}
		return;
	}
	if (rel)
		return;
	if (c == 0x52)
		M8(0x417) ^= ext ? 0x80 : 0;
	key_down(c, ext);
}

static int keyboard(void)
{
	int k;
	switch (AH) {
	case 0x00: case 0x10:
		k = key_get(1);
		if (k < 0)
			return AGAIN;
		if (AH == 0 && (k & 0xFF) == 0xE0 && k >> 8)
			k &= 0xFF00;
		if (AH == 0 && k >> 8 == 0xE0)
			k = (k & 0xFF) == '/' ? 0x352F : 0x1C00 | (k & 0xFF);
		SETAX((u32)k);
		break;
	case 0x01: case 0x11: {
		static u32 idle;
		k = key_get(0);
		set_zero(k < 0);
		if (k < 0) {
			if (++idle > 200) {             /* it only waits: let others run */
				idle = 0;
				nap();
			}
			break;
		}
		idle = 0;
		if (AH == 1 && (k & 0xFF) == 0xE0 && k >> 8)
			k &= 0xFF00;
		if (AH == 1 && k >> 8 == 0xE0)
			k = (k & 0xFF) == '/' ? 0x352F : 0x1C00 | (k & 0xFF);
		SETAX((u32)k);
		break;
	}
	case 0x02: SETAL(M8(0x417)); break;
	case 0x12: SETAX((u32)((M8(0x418) & 3) | (M8(0x496) & 0xC)) << 8 | M8(0x417)); break;
	case 0x05:
		key_put(CX);
		SETAL(0);
		break;
	}
	return DONE;
}

/* ---- the mouse, INT 33h: 640 by 200 in text modes ----------------------------------------- */

static struct {
	int x, y, x0, y0, x1, y1, b, mx, my, hidden;
	int presses[2], releases[2];
	u32 mask, seg, off, events;
	int calling;
	struct vm86 back;
} ms = { .x1 = 639, .y1 = 199, .hidden = 1 };

#define NWAIT 16
static struct mev { u32 events; int b, x, y, mx, my; } wait_[NWAIT];
static int nwait;

static void mouse_tick(void)
{
	long m[3];
	if (!__x86_trap14((long)X_VMINPUT, 3L, (long)m))
		return;
	int b = (int)m[2];
	if (m[0] || m[1])
		ms.events |= 1;
	ms.mx += (int)m[0];
	ms.my += (int)m[1];
	ms.x += (int)m[0];
	ms.y += (int)m[1];
	if (ms.x < ms.x0) ms.x = ms.x0;
	if (ms.x > ms.x1) ms.x = ms.x1;
	if (ms.y < ms.y0) ms.y = ms.y0;
	if (ms.y > ms.y1) ms.y = ms.y1;
	for (int i = 0; i < 2; i++)
		if ((b ^ ms.b) >> i & 1) {
			ms.events |= (b >> i & 1 ? 2u : 4u) << (2 * i);
			if (b >> i & 1) ms.presses[i]++;
			else ms.releases[i]++;
		}
	ms.b = b;
	if (!ms.mask)
		nwait = 0;
	else if (ms.events & ms.mask) {         /* moves are put together, a button's each stay by themselves */
		struct mev e = { ms.events, ms.b, ms.x, ms.y, ms.mx, ms.my };
		if (nwait && ((e.events | wait_[nwait - 1].events) == 1 || nwait == NWAIT)) {
			e.events |= wait_[nwait - 1].events;
			nwait--;
		}
		wait_[nwait++] = e;
	}
	ms.events = 0;
}

int mouse_waits(void) { return nwait && ms.mask && !ms.calling && !in_service; }

/* The program's own handler hears of it, as soon as interrupts are on: many games have them off nearly always. A far
 * call, back through the stub of interrupt F1. */
void mouse_tell(void)
{
	struct mev e = wait_[0];
	nwait--;
	memmove(wait_, wait_ + 1, (size_t)nwait * sizeof e);
	ms.calling = 1;
	if (cpu.pm) {
		dpmi_far(ms.seg, ms.off, e.events & ms.mask, (u32)e.b, (u32)e.x, (u32)e.y, (u32)e.mx, (u32)e.my);
		ms.calling = 0;
		return;
	}
	ms.back = cpu;
	SET16(cpu.esp, SP - 4);
	M16(LIN(cpu.ss, SP)) = STUBS + 4 * 0xF1;
	M16(LIN(cpu.ss, SP + 2)) = ROM;
	SETAX(e.events & ms.mask);
	SET16(cpu.ebx, e.b);
	SET16(cpu.ecx, e.x);
	SET16(cpu.edx, e.y);
	SET16(cpu.esi, e.mx);
	SET16(cpu.edi, e.my);
	cpu.ds = 0;
	cpu.cs = ms.seg;
	cpu.eip = ms.off;
}

static int mode_w = 640, mode_h = 200, cell_w = 8;      /* the mouse's coordinates */

void mouse_mode(int m)                  /* the program sets this video mode */
{
	mode_w = 640;
	mode_h = m == 0x0F || m == 0x10 ? 350 : m == 0x11 || m == 0x12 ? 480 : 200;
	cell_w = m <= 3 || m == 7 ? 8 : 1;
	ms.x0 = ms.y0 = 0;
	ms.x1 = mode_w - 1;
	ms.y1 = mode_h - 1;
	ms.hidden = 1;
	mouse_draw(-1, 0, 0);                   /* the screen is cleared: nothing to put back */
}

static void mouse_show(void) { mouse_draw(ms.hidden <= 0, ms.x, ms.y); }

u16 mouse_shape[32] = {
	0x3FFF, 0x1FFF, 0x0FFF, 0x07FF, 0x03FF, 0x01FF, 0x00FF, 0x007F,
	0x003F, 0x001F, 0x01FF, 0x10FF, 0x30FF, 0xF87F, 0xF87F, 0xFC7F,
	0x0000, 0x4000, 0x6000, 0x7000, 0x7800, 0x7C00, 0x7E00, 0x7F00,
	0x7F80, 0x7C00, 0x6C00, 0x4600, 0x0600, 0x0300, 0x0300, 0x0000 };
int mouse_hx, mouse_hy;

static int mouse(void)
{
	switch (AX) {
	case 0x00: case 0x21:
		ms.x0 = ms.y0 = 0;
		ms.x1 = 639;
		ms.y1 = cell_w == 8 ? (int)rows() * 8 - 1 : mode_h - 1;
		ms.x = 320;
		ms.y = ms.y1 / 2;
		ms.hidden = 1;
		ms.mask = 0;
		SETAX(0xFFFF);
		SET16(cpu.ebx, 2);
		break;
	case 0x01: if (ms.hidden > 0) ms.hidden--; if (hw) mouse_show(); break;
	case 0x02: ms.hidden++; if (hw) mouse_show(); break;
	case 0x09:
		mouse_hx = (short)BX;
		mouse_hy = (short)CX;
		memcpy(mouse_shape, PTR(cpu.es, DX), 64);
		break;
	case 0x03:
		SET16(cpu.ebx, ms.b);
		SET16(cpu.ecx, ms.x & -cell_w);
		SET16(cpu.edx, ms.y & -cell_w);
		break;
	case 0x04: ms.x = (int)CX; ms.y = (int)DX; break;
	case 0x05: case 0x06: {
		int i = BX & 1, *n = AX == 5 ? ms.presses : ms.releases;
		SETAX(ms.b);
		SET16(cpu.ebx, n[i]);
		n[i] = 0;
		SET16(cpu.ecx, ms.x & -cell_w);
		SET16(cpu.edx, ms.y & -cell_w);
		break;
	}
	case 0x07: ms.x0 = (int)CX; ms.x1 = (int)DX; break;
	case 0x08: ms.y0 = (int)CX; ms.y1 = (int)DX; break;
	case 0x0B:
		SET16(cpu.ecx, ms.mx);
		SET16(cpu.edx, ms.my);
		ms.mx = ms.my = 0;
		break;
	case 0x0C: ms.mask = CX; ms.seg = cpu.es; ms.off = DX; break;
	case 0x14: {                            /* the same, and the one before is given back (Ultima VIII) */
		u32 m = ms.mask, sg = ms.seg, o = ms.off;
		ms.mask = CX; ms.seg = cpu.es; ms.off = DX;
		SET16(cpu.ecx, m); SET16(cpu.edx, o); cpu.es = sg;
		break;
	}
	case 0x24: SET16(cpu.ebx, 0x0800); SET16(cpu.ecx, 0x0400); break;
	}
	return DONE;
}

int mouse_cell(void) { return ms.hidden > 0 ? -1 : ms.y / 8 * 80 + ms.x / 8; }
int mouse_shown(int *x, int *y) { *x = ms.x; *y = ms.y; return ms.hidden <= 0; }

/* ---- the timer, the clock ----------------------------------------------------------------- */

static u32 divisor = 65536, squarewave;
static u32 last, backlog, frame;

static u32 count;                       /* the timer's, since it was last full */

/* The kernel does the timer's latching and reading (tos/vm86.h); what is left
 * for us, word accesses for one, is as exact as a tick of ours. */
void pit_before(void)
{
	cpu.pitdiv = divisor;
	cpu.pitcount = count;
	cpu.pithz = last;
	cpu.pithalf = squarewave;
}

static void pit_latch(void)
{
	u32 v = count < divisor ? count : divisor - 1;
	cpu.pitlatch = squarewave ? divisor - v * 2 % divisor : divisor - v;
}

/* Ctrl-Alt-Del, whoever has the keyboard interrupt: out of here */
static int held;                        /* 1 Ctrl, 2 Alt */
int bios_ends(int k)
{
	int key = k & 0x7F, bit = key == 0x1D ? 1 : key == 0x38 ? 2 : 0;
	held = k & 0x80 ? held & ~bit : held | bit;
	return k == 0x53 && held == 3;
}

void bios_tick(void)
{
	u32 now = hz200(), dt = now - last;
	if (!dt || in_bios)
		return;
	last = now;
	if (dt > 200)
		dt = 200;
	count += dt * 5966;
	while (count >= divisor) {
		count -= divisor;
		if (backlog < 32)
			backlog++;
	}
	snd_tick();
	ipx_tick();
	if (dpmi_depth() > 1 && backlog > 1)
		backlog = 1;                    /* a handler that is slower than its timer: ticks are lost */
	if (backlog && dpmi_depth() < 2 && !(in_service & 1) && !(mask & 1)) {
		backlog--;
		irq_raise(0);
	}
	if (kbd_nsay) {                         /* it interrupts for each answer too */
		if (!kbd_told && !(in_service & 2) && !(mask & 2)) {
			kbd_told = 1;
			irq_raise(1);
		}
	} else if (!kbd_full && !(in_service & 2) && !(mask & 2)) {
		long k = pad_next(held == 1);
		if (k >= 0) {
			if (bios_ends((int)k)) {
				shell_quiet = 1;        /* no "Press a key": it would take a second Ctrl-Alt-Del apart, and TOS start again */
				quit(255);
			}
			if ((k == 0x57 || k == 0x58) && held == 1) {    /* Ctrl-F11, Ctrl-F12: slower, faster */
				speed_key(k == 0x58);
				return;
			}
			kbd_data = (u8)k;
			kbd_full = 1;
			kbd_said = 0;
			irq_raise(1);
		}
	}
	mouse_tick();
	if (hw)
		mouse_show();
	if (console && memcmp(mem + VIDEO, mirror, sizeof mirror))
		go_full();                      /* it writes to the screen itself */
	frame += dt;
	if (frame >= 6) {
		frame = 0;
		screen_draw();
	}
}

void bios_irq_taken(int n) { in_service |= 1u << n; }

int bios_irq(u32 raised)
{
	raised &= ~mask;
	if (dpmi_depth() > 3)                   /* enough of them inside each other: these wait */
		return -1;
	for (int n = 0; n < 8 && !(in_service >> n & 1); n++)   /* the lower ones come first */
		if (raised >> n & 1)
			return n;
	return -1;
}

static u32 bcd(u32 v) { return v / 10 << 4 | v % 10; }

static int clock(void)
{
	u32 t = (u32)Tgettime(), d = (u32)Tgetdate();
	switch (AH) {
	case 0x00:
		SET16(cpu.ecx, M16(0x46E));
		SET16(cpu.edx, M16(0x46C));
		SETAL(M8(0x470));
		M8(0x470) = 0;
		{
			static u32 polls;               /* a loop that waits for the clock */
			if (++polls > 500) {
				polls = 0;
				nap();
			}
		}
		break;
	case 0x01: M16(0x46E) = (u16)CX; M16(0x46C) = (u16)DX; break;
	case 0x02:
		SET16(cpu.ecx, bcd(t >> 11 & 31) << 8 | bcd(t >> 5 & 63));
		SET16(cpu.edx, bcd((t & 31) * 2) << 8);
		set_carry(0);
		break;
	case 0x04: {
		u32 y = 1980 + (d >> 9 & 127);
		SET16(cpu.ecx, bcd(y / 100) << 8 | bcd(y % 100));
		SET16(cpu.edx, bcd(d >> 5 & 15) << 8 | bcd(d & 31));
		set_carry(0);
		break;
	}
	default: set_carry(1); break;
	}
	return DONE;
}

/* ---- ports ----------------------------------------------------------------------------------- */

static u8 crtc[64], crtc_i, port61, cmos_i, seq_i, gfx_i, seq[8] = { 3, 0, 3, 0, 2 }, gfx[16];

static u32 pic_isr;

static u32 in8(u32 p)
{
	u32 v;
	if (snd_in(p, &v)) {
#ifdef TRACE
		static int c; static u32 lp, lv; if (p >= 0x220 && p < 0x230 && (p != lp || v != lv) && c++ < 300) fprintf(stderr, "IN %x %x at %04x:%04x\r\n", p, v, cpu.cs, cpu.eip); lp = p; lv = v;
#endif
		return v;
	}
	switch (p) {
	case 0x20: return pic_isr ? in_service : 0;
	case 0xA0: return 0;
	case 0x21: return mask;
	case 0xA1: return 0xFF;
	case 0x40: {
		if (!(cpu.pitst & 1))
			pit_latch();
		u32 v = cpu.pitst & 2 ? cpu.pitlatch >> 8 : cpu.pitlatch;
		cpu.pitst = cpu.pitst & 2 ? 0 : cpu.pitst | 2;
		return v & 0xFF;
	}
	case 0x42: return hz200() & 0xFF;
	case 0x60:
		if (kbd_nsay)
			return kbd_heard();
		if (kbd_said)
			return kbd_said & 0xFF;
		kbd_full = 0;
		return kbd_data;
	case 0x61: port61 ^= 0x10; return port61;       /* the refresh bit toggles */
	case 0x64: return 0x14u | (u32)(kbd_full || kbd_nsay);
	case 0x71: {
		u32 t = (u32)Tgettime(), d = (u32)Tgetdate();
		switch (cmos_i & 0x7F) {
		case 0: return bcd((t & 31) * 2);
		case 2: return bcd(t >> 5 & 63);
		case 4: return bcd(t >> 11 & 31);
		case 7: return bcd(d & 31);
		case 8: return bcd(d >> 5 & 15);
		case 9: return bcd((d >> 9 & 127) + 80) & 0xFF;
		case 0x0A: return 0x26;
		case 0x0B: return 2;
		case 0x0D: return 0x80;
		case 0x15: return 0x80;
		case 0x16: return 2;
		case 0x32: return 0x20;
		}
		return 0;
	}
	case 0x3C5: return seq[seq_i & 7];
	case 0x3CF: return gfx[gfx_i & 15];
	case 0x3CC: return 0x67;
	case 0x3D4: return crtc_i;
	case 0x3D5: {
		u32 pos = M16(0x450 + 2u * M8(0x462));
		pos = (pos >> 8) * M16(0x44A) + (pos & 0xFF) + M16(0x44E) / 2u;
		if (crtc_i == 0x0E) return pos >> 8;
		if (crtc_i == 0x0F) return pos & 0xFF;
		return crtc[crtc_i & 63];
	}
	case 0x3DA: {                                   /* retrace: 70 times a second, for a few reads; programs count time by it */
		static u32 n, frame_, left_;
		u32 f = hz200() * 7 / 20;
		n++;
		if (f != frame_) {
			frame_ = f;
			left_ = 16;
		}
		if (left_) {
			left_--;
			return 9;
		}
		return n >> 2 & 1;
	}
	}
	return 0xFF;
}

static void out8(u32 p, u32 v)
{
	static u32 mode = 3, low, div2, half2;
	static int second;
#ifdef TRACE
	{ static int c; if (p != 0x20 && p != 0x388 && p != 0x389 && c++ < 400) fprintf(stderr, "OUT %x %x\r\n", p, v); }
#endif
	if (snd_out(p, v))
		return;
	switch (p) {
	case 0x60: kbd_command(v & 0xFF); break;
	case 0x64: kbd_controller(v & 0xFF); break;
	case 0x20:
		if ((v & 0x98) == 0x08) {       /* what to read: drivers on interrupt 7 ask if it was a real one */
			if (v & 2)
				pic_isr = v & 1;
			break;
		}
		{
			u32 was = in_service;
			if ((v & 0xE0) == 0x20) in_service &= in_service - 1;   /* the most urgent one is done */
			else if ((v & 0xE0) == 0x60) in_service &= ~(1u << (v & 7));
			gus_eoi(was & ~in_service);
		}
		break;
	case 0x21: mask = v; break;
	case 0x43:
		if (v >> 6 == 2)
			half2 = 0;
		if (v >> 6 == 0) {
			if (!(v & 0x30)) {
				pit_latch();
				cpu.pitst = 1;
			} else {
				mode = v >> 4 & 3;
				second = 0;
				cpu.pitst = 0;
				squarewave = (v >> 1 & 3) == 3;
			}
		}
		break;
	case 0x40:
		if (mode == 3 && !second) {
			low = v;
			second = 1;
			break;
		}
		v = mode == 3 ? v << 8 | low : mode == 2 ? v << 8 : v;
		second = 0;
		divisor = v ? v : 65536;
		if (divisor < 1193)             /* more than 1000 a second don't come through */
			divisor = 1193;
		count = 0;                      /* it starts afresh */
		break;
	case 0x42:                              /* the speaker's pitch */
		div2 = half2 ? (div2 & 0xFF) | v << 8 : (div2 & 0xFF00) | v;
		half2 ^= 1;
		if (!half2)
			snd_speaker(port61, div2);
		break;
	case 0x61: port61 = (u8)v; snd_speaker(port61, div2); break;
	case 0x70: cmos_i = (u8)v; break;
	case 0x3C4: seq_i = (u8)v; break;
	case 0x3C5: seq[seq_i & 7] = (u8)v; break;
	case 0x3CE: gfx_i = (u8)v; break;
	case 0x3CF: gfx[gfx_i & 15] = (u8)v; break;
	case 0x3D4: crtc_i = (u8)v; break;
	case 0x3D5: {
		crtc[crtc_i & 63] = (u8)v;
		u32 pos = 0x450 + 2u * M8(0x462);
		if (crtc_i == 0x0E || crtc_i == 0x0F) {
			u32 o = (u32)crtc[0x0E] << 8 | crtc[0x0F];
			o -= M16(0x44E) / 2u;
			M8(pos + 1) = (u8)(o / 80);
			M8(pos) = (u8)(o % 80);
		} else if (crtc_i == 0x0C || crtc_i == 0x0D)
			M16(0x44E) = (u16)(((u32)crtc[0x0C] << 8 | crtc[0x0D]) * 2);
		else if (crtc_i == 0x0A)
			M8(0x461) = (u8)v;
		else if (crtc_i == 0x0B)
			M8(0x460) = (u8)v;
		break;
	}
	}
}

u32 port_in(u32 p, int size)
{
	u32 v;
	if (p >= 0xCF8 && voodoo_in(p, size, &v))
		return v;
	if (soft_vga && vga_on() && vga_in(p, &v)) {
		for (int i = 1; i < size; i++) {
			u32 b = 0xFF;
			(void)vga_in(p + (u32)i, &b);
			v |= b << (8 * i);
		}
		return v;
	}
	v = in8(p);
	for (int i = 1; i < size; i++)
		v |= in8(p + (u32)i) << (8 * i);
	return v;
}

void port_out(u32 p, u32 v, int size)
{
	if (p >= 0xCF8 && voodoo_out(p, v, size))
		return;
	if (soft_vga && vga_on() && p >= 0x3C0 && p <= 0x3DA) {
		for (int i = 0; i < size; i++)
			(void)vga_out(p + (u32)i, v >> (8 * i) & 0xFF);
		return;
	}
	for (int i = 0; i < size; i++)
		out8(p + (u32)i, v >> (8 * i) & 0xFF);
}

/* ---- the services ------------------------------------------------------------------------------- */

int bios_service(int n)
{
	switch (n) {
	case 0x00:
		trouble("divided by zero at %04x:%04x", M16(LIN(cpu.ss, SP + 2)), M16(LIN(cpu.ss, SP)));
		quit(255);
		break;
	case 0x06: case 0x07: {
		u32 s = M16(LIN(cpu.ss, SP + 2)), o = M16(LIN(cpu.ss, SP));
		const u8 *b = PTR(s, o);
		trouble("%s: %02x %02x %02x %02x at %04x:%04x", n == 6 ? "invalid instruction" : "no maths chip in this PC",
		        b[0], b[1], b[2], b[3], s, o);
		quit(255);
		break;
	}
	case 0x08:                              /* the ROM goes on to INT 1Ch */
		if (++M32(0x46C) >= 0x1800B0) {
			M32(0x46C) = 0;
			M8(0x470) = 1;
		}
		in_service &= ~1u;
		return DONE;
	case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F:       /* nobody's interrupt */
		gus_eoi(in_service & 1u << (n - 8));
		in_service &= ~(1u << (n - 8));
		return DONE;
	case 0x09: key_service(); return DONE;
	case 0x10: return video();
	case 0x11: SETAX(M16(0x410)); return DONE;
	case 0x12: SETAX(M16(0x413)); return DONE;
	case 0x13: SETAX(0x0100); set_carry(1); return DONE;
	case 0x14: SETAX(0); return DONE;
	case 0x15:
		switch (AH) {
		case 0x86: {
			u32 us = CX << 16 | DX, t = hz200() + us / 5000;
			while ((int)(t - hz200()) > 0)
				nap();
			set_carry(0);
			return DONE;
		}
		case 0x84: {                    /* the joystick: DX 0 buttons, 1 axes */
			struct joy j = { .size = sizeof j };
			if (DX > 1 || __x86_trap14((long)X_JOY, (long)&j, 0L, 0L) != 1)
				break;
			if (!DX)
				SETAL(~(u32)j.buttons << 4 & 0xF0);
			else {
				u32 v[4];
				for (int i = 0; i < 4; i++)
					v[i] = j.axes >> i & 1 ? (u32)(j.axis[i] + 512) * 25 / 64 + 8 : 0;
				SETAX(v[0]);
				SET16(cpu.ebx, v[1]);
				SET16(cpu.ecx, v[2]);
				SET16(cpu.edx, v[3]);
			}
			set_carry(0);
			return DONE;
		}
		case 0x88: SETAX(0); set_carry(0); return DONE;
		case 0x4F: return DONE;
		}
		SETH(cpu.eax, 0x86);
		set_carry(1);
		return DONE;
	case 0x16: return keyboard();
	case 0x17: SETH(cpu.eax, 0x30); return DONE;
	case 0x18: case 0x19: quit(0); break;
	case 0x1A: return clock();
	case 0x29: tty((u8)AL); return DONE;
	case 0x33: return mouse();
	case 0x67: return ems_service();
	case 0xF3: xms_service(); return DONE;
	case 0xF5: dpmi_enter(); return STAY;
	case 0x7A: if (!ipx_there()) return -1; ipx_service(); return DONE;
	case 0xF6: ipx_service(); return DONE;
	case 0xF7: ipx_told(); return STAY;
	case 0xF1:                              /* the mouse handler is back */
		if (ms.calling) {
			cpu = ms.back;
			ms.calling = 0;
		}
		return STAY;
	}
	return -1;
}

static int joystick;                    /* 1: an ordinary one, 2: a digital one */
int bios_stick(void) { return joystick == 2; }

void bios_init(void)
{
	for (u32 n = 0; n < 256; n++) {
		u32 a = ROM * 16 + STUBS + 4 * n;
		M8(a) = 0xF4;                           /* hlt; iret */
		M8(a + 1) = 0xCF;
		if (n == 0xF6)                          /* IPX: a far call */
			M8(a + 1) = 0xCB;
		if (n == 8) {                           /* hlt; int 1Ch; iret */
			M8(a + 1) = 0xCD;
			M8(a + 2) = 0x1C;
			M8(a + 3) = 0xCF;
		}
		/* those nobody uses are alike, or empty, as on a PC: DOS/4GW looks for such */
		if (n >= 0x60 && n != 0x67 && (n < 0x68 || n >= 0x78))
			continue;
		M16(4 * n) = (u16)(STUBS + 4 * (n > 0x33 && n != 0x67 ? 0x2C : n));
		M16(4 * n + 2) = ROM;
	}
	memcpy(mem + 0xFFFF5, "01/01/92\0\374", 10);
	M8(0xFFFF0) = 0xCD;                             /* reset: INT 19h */
	M8(0xFFFF1) = 0x19;
	{ struct joy j = { .size = sizeof j }; joystick = __x86_trap14((long)X_JOY, (long)&j, 0L, 0L) == 1 ? j.type : 0; }
	M16(0x410) = joystick ? 0x1026 : 0x0026;                            /* mouse, maths chip, 80 columns in colour */
	M16(0x413) = 640;
	M16(0x41A) = M16(0x41C) = M16(0x480) = 0x1E;
	M16(0x482) = 0x3E;
	M8(0x496) = 0x10;                               /* a 101-key keyboard */
	M8(0x449) = 3;
	M16(0x44A) = 80;
	M16(0x44C) = 0x1000;
	M16(0x460) = 0x0D0E;
	M16(0x463) = 0x3D4;
	M8(0x465) = 0x29;
	M8(0x484) = 24;
	M16(0x485) = 16;
	M8(0x487) = 0x60;
	M8(0x488) = 0xF9;
	M8(0x489) = 0x51;
	M8(0x48A) = 8;
	for (u32 a = VIDEO; a < VIDEO + 0x8000; a += 2)
		M16(a) = 0x0720;
	for (u32 i = 0; i < 80 * 25; i++)
		mirror[i] = 0x0720;
	u32 t = (u32)Tgettime();
	u32 s = (t >> 11 & 31) * 3600 + (t >> 5 & 63) * 60 + (t & 31) * 2;
	M32(0x46C) = s * 18 + s * 2065 / 10000;
	last = hz200();
}

/* after screen_init has the fonts */
void bios_fonts(void)
{
	if (hw_can()) {                         /* the card's own will be there */
		screen_vector();
		return;
	}
	M16(0xC0000) = 0xAA55;
	memcpy(mem + ROMFONT, fonts, sizeof fonts);
	M16(0x1F * 4) = 0x100 + 1024;
	M16(0x1F * 4 + 2) = 0xC000;
	M16(0x43 * 4) = 0x100 + 5632;
	M16(0x43 * 4 + 2) = 0xC000;
}
