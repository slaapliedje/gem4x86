/*
 * SPEC68K.PRG: 48 colours a line, the way Spectrum 512 does it: in step with
 * the video counter, the whole palette three times a line, 199 lines. The
 * picture has colour x / 4 % 16 at pixel x; line y, palette set s, colour c
 * is the ST colour (y + s * 7 + c * 31) & 0x777. tests/spec.py knows that too
 * and looks at the screen.
 */
#include <string.h>
#include <gem.h>
#include <osbind.h>

static unsigned short pal[200 * 48 + 16];
unsigned short *spec_from;
extern void spec_vbl(void);
__asm__(
"	.text\n"
"_spec_vbl:	movem.l	%d0-%d7/%a0-%a6,-(%sp)\n"
"	move.w	%sr,-(%sp)\n"
"	ori.w	#0x700,%sr\n"
"	lea	0xFFFF8240.w,%a4\n"
"	move.l	_spec_from,%a3\n"
"1:	tst.b	0xFFFF8209.w\n"
"	beq.s	1b\n"
"	move.w	#198,%d7\n"
"2:	lea	(%a4),%a0\n"
"	lea	(%a4),%a1\n"
"	lea	(%a4),%a2\n"
"	.rept	8\n	move.l	(%a3)+,(%a0)+\n	.endr\n"
"	.rept	8\n	move.l	(%a3)+,(%a1)+\n	.endr\n"
"	.rept	8\n	move.l	(%a3)+,(%a2)+\n	.endr\n"
"	dbf	%d7,2b\n"
"	move.w	(%sp)+,%sr\n"
"	movem.l	(%sp)+,%d0-%d7/%a0-%a6\n"
"	rts\n");

static long in(void) { ((long *)*(long *)0x456)[1] = (long)spec_vbl; return 0; }
static long out(void) { ((long *)*(long *)0x456)[1] = 0; return 0; }

int main(void)
{
	short *s = (short *)Physbase();
	int x, y, k, p;

	appl_init();
	graf_mouse(M_OFF, 0L);
	for (y = 0; y < 200; y++)
		for (x = 0; x < 320; x += 16)
			for (p = 0; p < 4; p++) {
				short v = 0;
				for (k = 0; k < 16; k++)
					v = v << 1 | ((x + k) / 4 % 16 >> p & 1);
				s[80 * y + x / 4 + p] = v;
			}
	for (y = 1; y < 200; y++)
		for (k = 0; k < 48; k++)
			pal[(y - 1) * 48 + k] = (y + k / 16 * 7 + k % 16 * 31) & 0x777;
	/* the first set is written last: it is for the next frame */
	memcpy(pal + 199 * 48, pal, 32);
	spec_from = pal + 16;
	Supexec(in);
	evnt_timer(25000);
	Supexec(out);
	graf_mouse(M_ON, 0L);
	appl_exit();
	return 0;
}
