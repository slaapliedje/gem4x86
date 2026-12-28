/*
 * LINE68K.PRG: the Line-A calls. Draws with each one on a piece of the
 * screen, reads it back with $A002 and writes the pixels to LINE68K.OUT.
 * line68k.txt is what a Falcon (TOS 4.04 in Hatari, 16 colours) writes.
 * Colours are 0 to 15, and XOR only on 0 and 15: with more planes an ST's
 * colour 15 and black are otherwise not the same.
 */
#include <stdio.h>
#include <string.h>
#include <gem.h>
#include <osbind.h>

#define W 48
#define H 20
#define OX 32
#define OY 64

static char *la;                        /* the variables */
static short **fonts;
#define V(off) (*(short *)(la + (off)))
#define L(off) (*(long *)(la + (off)))
static short contrl[12], intin[64], ptsin[64], intout[64], ptsout[64];
static FILE *out;

static void a000(void)
{
	register char *a0 __asm__("a0");
	register short **a1 __asm__("a1");
	__asm__ volatile(".word 0xA000" : "=a"(a0), "=a"(a1) : : "d0", "d1", "d2", "a2", "memory", "cc");
	la = a0;
	fonts = a1;
}
#define CALL(n) \
	__asm__ volatile("movem.l %%d2-%%d7/%%a2-%%a6,-(%%sp)\n\t.word " #n "\n\tmovem.l (%%sp)+,%%d2-%%d7/%%a2-%%a6" \
	                 : : : "d0", "d1", "a0", "a1", "memory", "cc")

static int getpix(int x, int y)
{
	register short d0 __asm__("d0");
	ptsin[0] = x;
	ptsin[1] = y;
	__asm__ volatile("movem.l %%d2-%%d7/%%a2-%%a6,-(%%sp)\n\t.word 0xA002\n\tmovem.l (%%sp)+,%%d2-%%d7/%%a2-%%a6"
	                 : "=d"(d0) : : "d1", "a0", "a1", "memory", "cc");
	return d0 & 15;
}

static void colour(int c)
{
	V(24) = c & 1;
	V(26) = c >> 1 & 1;
	V(28) = c >> 2 & 1;
	V(30) = c >> 3 & 1;
}

static short solid = -1;

static void rect(int x1, int y1, int x2, int y2, int c)
{
	colour(c);
	V(36) = 0;
	L(46) = (long)&solid;
	V(50) = 0;
	V(52) = 0;
	V(54) = 0;
	V(38) = OX + x1; V(40) = OY + y1; V(42) = OX + x2; V(44) = OY + y2;
	CALL(0xA005);
}

static void clear(int c) { rect(0, 0, W - 1, H - 1, c); }

static void dump(const char *name)
{
	int x, y;
	fprintf(out, "%s\n", name);
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			int v = getpix(OX + x, OY + y);
			fputc(v ? "0123456789abcdef"[v] : '.', out);
		}
		fputc('\n', out);
	}
}

static void line(int x1, int y1, int x2, int y2, int c, int mask, int mode, int last)
{
	colour(c);
	V(32) = last;
	V(34) = mask;
	V(36) = mode;
	V(38) = OX + x1; V(40) = OY + y1; V(42) = OX + x2; V(44) = OY + y2;
	CALL(0xA003);
}

static short pat[4] = { 0xF0F0, 0xAAAA, 0x0F0F, 0x8001 };

static void blit(short *b)
{
	register short *a6 __asm__("d0") = b;
	__asm__ volatile("movem.l %%d2-%%d7/%%a2-%%a6,-(%%sp)\n\tmove.l %0,%%a6\n\t.word 0xA007\n\tmovem.l (%%sp)+,%%d2-%%d7/%%a2-%%a6"
	                 : "+d"(a6) : : "d1", "a0", "a1", "memory", "cc");
}

static void setl(short *p, long v) { memcpy(p, &v, 4); }

static void glyph(int ch, int x, int y, int style, int mode, int chup, int fg)
{
	char *f = (char *)fonts[1];
	short *off = *(short **)(f + 72);
	ch -= *(short *)(f + 36);
	V(36) = mode;
	V(54) = 0;
	V(64) = 0x8000;
	V(66) = 0;
	V(68) = 0;
	V(70) = 1;
	V(72) = off[ch];
	V(74) = 0;
	V(76) = OX + x;
	V(78) = OY + y;
	V(80) = off[ch + 1] - off[ch];
	V(82) = *(short *)(f + 82);
	L(84) = *(long *)(f + 76);
	V(88) = *(short *)(f + 80);
	V(90) = style;
	V(92) = *(short *)(f + 62);
	V(94) = *(short *)(f + 64);
	V(96) = *(short *)(f + 58);
	V(98) = 0;
	V(100) = 0;
	V(102) = 0;
	V(104) = chup;
	V(106) = fg;
	CALL(0xA008);
}

static short sprite[37], save[5 + 32 * 32];
static short mem[8 * 20 * 8];           /* a form of up to 8 planes */

static void draw_sprite(int x, int y)
{
	register long d0 __asm__("d0") = x, d1 __asm__("d1") = y;
	register short *a0 __asm__("a0") = sprite, *a1 __asm__("a1") = save;
	__asm__ volatile("movem.l %%d2-%%d7/%%a2-%%a6,-(%%sp)\n\tmove.l %%a1,%%a2\n\t.word 0xA00D\n\tmovem.l (%%sp)+,%%d2-%%d7/%%a2-%%a6"
	                 : "+d"(d0), "+d"(d1), "+a"(a0), "+a"(a1) : : "memory", "cc");
}
static void undraw_sprite(void)
{
	register short *a1 __asm__("a1") = save;
	__asm__ volatile("movem.l %%d2-%%d7/%%a2-%%a6,-(%%sp)\n\tmove.l %%a1,%%a2\n\t.word 0xA00C\n\tmovem.l (%%sp)+,%%d2-%%d7/%%a2-%%a6"
	                 : "+a"(a1) : : "d0", "d1", "a0", "memory", "cc");
}

int main(void)
{
	static short b[38];
	int i, m;

	appl_init();
	if (!(out = fopen("LINE68K.OUT", "w")))
		return 1;
	a000();
	CALL(0xA00A);
	L(4) = (long)contrl;
	L(8) = (long)intin;
	L(12) = (long)ptsin;
	L(16) = (long)intout;
	L(20) = (long)ptsout;
	int planes = V(0) > 8 ? 4 : V(0);

	clear(0);
	for (i = 0; i < 16; i++) {
		ptsin[0] = OX + i * 3;
		ptsin[1] = OY + i;
		intin[0] = i;
		CALL(0xA001);
	}
	dump("put pixel, colours 0 to 15");

	clear(0);
	line(0, 0, 47, 19, 15, 0xFFFF, 0, 0);
	line(0, 19, 47, 10, 5, 0xFFFF, 0, 0);
	line(5, 0, 9, 19, 3, 0xFFFF, 0, 0);
	line(40, 19, 36, 0, 9, 0xFFFF, 0, 0);
	line(20, 3, 20, 17, 12, 0xFFFF, 0, 0);
	line(2, 5, 46, 5, 6, 0xFFFF, 0, 0);
	line(30, 18, 30, 18, 7, 0xFFFF, 0, 0);
	dump("lines");
	clear(3);
	for (m = 0; m < 2; m++)
		line(0, 2 + 4 * m, 47, 2 + 4 * m, 5, 0xF0F0, m, 0);
	line(0, 14, 47, 14, 5, 0xF0F0, 3, 0);
	line(0, 17, 30, 17, 15, 0xFFFF, 0, 1);
	dump("lines with a mask, replace, transparent, reverse; without the last pixel");
	clear(0);
	line(0, 4, 47, 4, 15, 0xFF00, 2, 0);
	line(8, 4, 39, 4, 15, 0xFFFF, 2, 0);
	dump("xor lines");

	clear(0);
	colour(9);
	L(46) = (long)pat;
	V(50) = 3;
	for (m = 0; m < 4; m++) {
		if (m == 2)
			colour(15);
		V(36) = m;
		V(38) = OX + 3; V(42) = OX + 40; V(40) = OY + 2 + 4 * m;
		CALL(0xA004);
	}
	dump("horizontal lines in a pattern, four modes");

	clear(0);
	rect(4, 2, 30, 12, 6);
	colour(9);
	V(36) = 1;
	L(46) = (long)pat;
	V(50) = 3;
	V(54) = 1;
	V(56) = OX + 10; V(58) = OY + 5; V(60) = OX + 43; V(62) = OY + 16;
	V(38) = OX + 0; V(40) = OY + 0; V(42) = OX + 47; V(44) = OY + 19;
	CALL(0xA005);
	dump("rectangles, one clipped with a pattern");

	clear(0);
	{
		static const short tri[] = { 5, 1, 44, 8, 20, 18, 5, 1 };
		for (i = 0; i < 8; i += 2) {
			ptsin[i] = OX + tri[i];
			ptsin[i + 1] = OY + tri[i + 1];
		}
		contrl[1] = 3;
		colour(12);
		V(36) = 0;
		L(46) = (long)&solid;
		V(50) = 0;
		V(54) = 1;
		V(56) = 0; V(58) = 0; V(60) = 639; V(62) = 399;
		for (i = 1; i < 18; i++) {
			V(40) = OY + i;
			CALL(0xA006);
		}
	}
	dump("polygon");

	clear(4);
	for (i = 0; i < 16; i++)                /* a one-plane form: a box with a cross */
		mem[i] = i == 0 || i == 15 ? 0xFFFF : 0x8001 | 1 << i | 0x8000u >> i;
	memset(b, 0, sizeof b);
	b[0] = 16; b[1] = 16; b[2] = planes; b[3] = 9; b[4] = 6;
	b[5] = 0x0D07; b[6] = 0x0F07;           /* overwritten below */
	((char *)&b[5])[0] = 0; ((char *)&b[5])[1] = 12; ((char *)&b[5])[2] = 3; ((char *)&b[5])[3] = 15;
	setl(&b[9], (long)mem);
	b[11] = 2; b[12] = 2; b[13] = 0;
	b[14] = OX + 3; b[15] = OY + 2;
	setl(&b[16], (long)Logbase());
	b[18] = 2 * V(0); b[19] = V(2); b[20] = 2;
	blit(b);
	memset(b, 0, sizeof b);
	b[0] = 16; b[1] = 16; b[2] = planes; b[3] = 15; b[4] = 0;
	((char *)&b[5])[0] = 5; ((char *)&b[5])[1] = 5; ((char *)&b[5])[2] = 7; ((char *)&b[5])[3] = 7;
	setl(&b[9], (long)mem);
	b[11] = 2; b[12] = 2;
	b[14] = OX + 25; b[15] = OY + 1;
	setl(&b[16], (long)Logbase());
	b[18] = 2 * V(0); b[19] = V(2); b[20] = 2;
	blit(b);
	dump("blits of a one-plane form: two colours, transparent");

	/* screen to memory, and back somewhere else */
	memset(mem, 0, sizeof mem);
	for (m = 0; m < 2; m++) {
		memset(b, 0, sizeof b);
		b[0] = 30; b[1] = 10; b[2] = planes; b[3] = 0; b[4] = 0;
		memset(&b[5], 3, 4);
		if (!m) {
			b[7] = OX + 2; b[8] = OY + 1;
			setl(&b[9], (long)Logbase());
			b[11] = 2 * V(0); b[12] = V(2); b[13] = 2;
			b[14] = 1; b[15] = 0;
			setl(&b[16], (long)mem);
			b[18] = 2 * planes; b[19] = 4 * planes; b[20] = 2;
		} else {
			b[7] = 1; b[8] = 0;
			setl(&b[9], (long)mem);
			b[11] = 2 * planes; b[12] = 4 * planes; b[13] = 2;
			b[14] = OX + 15; b[15] = OY + 9;
			setl(&b[16], (long)Logbase());
			b[18] = 2 * V(0); b[19] = V(2); b[20] = 2;
		}
		blit(b);
	}
	dump("a block of the screen to memory and back");
	for (i = 0; i < 10 * planes * 2; i += planes) {
		int k;
		for (k = 0; k < 4; k++)
			fprintf(out, "%04x ", (unsigned short)mem[i + k]);
		if (i / planes % 2)
			fputc('\n', out);
	}

	clear(0);
	glyph('A', 0, 0, 0, 0, 0, 15);
	fprintf(out, "destx moved by %d\n", V(76) - OX);
	glyph('g', 10, 0, 0, 1, 0, 3);
	glyph('A', 20, 0, 1, 0, 0, 5);
	glyph('R', 0, 10, 0, 0, 900, 15);
	glyph('R', 12, 10, 0, 0, 1800, 15);
	glyph('R', 24, 10, 0, 0, 2700, 15);
	dump("characters: plain, transparent, bold; turned three ways");

	clear(2);
	rect(10, 5, 30, 15, 7);
	sprite[0] = 2; sprite[1] = 1; sprite[2] = 1; sprite[3] = 0; sprite[4] = 15;
	for (i = 0; i < 16; i++) {
		sprite[5 + 2 * i] = 0xFFFFu << (15 - i);
		sprite[6 + 2 * i] = i > 1 && i < 15 ? (0x7FFFu << (15 - i)) & 0x7FFF & ~(1u << (15 - i)) : 0;
	}
	draw_sprite(OX + 8, OY + 3);
	dump("a sprite");
	undraw_sprite();
	dump("and without it");

	/* no $A00F: TOS's needs the VDI's inner state set up, and fills nothing here */
	clear(1);
	{
		static MFDB from, to;
		for (i = 0; i < 16; i++)
			mem[i] = 0xFF00u >> (i & 7);
		from.fd_addr = mem;
		from.fd_w = 16;
		from.fd_h = 16;
		from.fd_wdwidth = 1;
		from.fd_nplanes = 1;
		setl(&contrl[7], (long)&from);
		setl(&contrl[9], (long)&to);
		V(116) = -1;
		V(54) = 0;
		for (m = 1; m < 5; m++) {
			if (m == 3)
				continue;               /* XOR: not on this colour */
			intin[0] = m;
			intin[1] = 2;
			intin[2] = 3;
			ptsin[0] = ptsin[1] = 0;
			ptsin[2] = 9;
			ptsin[3] = 15;
			ptsin[4] = OX + m * 11 - 9;
			ptsin[5] = OY + 2;
			ptsin[6] = ptsin[4] + 9;
			ptsin[7] = OY + 17;
			CALL(0xA00E);
		}
	}
	dump("raster copies of a one-plane form");
	CALL(0xA009);
	fclose(out);
	appl_exit();
	return 0;
}
