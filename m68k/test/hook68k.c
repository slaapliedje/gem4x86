/*
 * HOOK68K.PRG: the vectors an ST program hangs itself into. Each hook only
 * counts; the program waits a second in the AES, then a second in a loop of
 * its own, and the counts must fit the clock. With HOOK68K.MOU in its
 * directory it also waits for the mouse to be moved and clicked.
 * HOOK68K.OUT must be all "ok" on an Atari (TOS 4.04 in Hatari) too.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <gem.h>
#include <osbind.h>

static FILE *out;
static volatile long n_etv, n_vbl, n_vblv, n_ta, n_tc, n_timv, n_but, n_mot, but_or, mot_x, mot_y;
static long old_etv, old_vblv, old_tc, old_timv, old_but, old_mot;
static short vh, vwork[57];

/* asm: a C function would save too little */
__asm__(
"	.text\n"
"_h_etv:	addq.l	#1,_n_etv\n"
"	move.l	_old_etv,-(%sp)\n"
"	rts\n"
"_h_vbl:	addq.l	#1,_n_vbl\n"
"	rts\n"
"_h_vblv:	addq.l	#1,_n_vblv\n"
"	move.l	_old_vblv,-(%sp)\n"
"	rts\n"
"_h_ta:	addq.l	#1,_n_ta\n"
"	move.b	#0xDF,0xFFFFFA0F.w\n"
"	rte\n"
"_h_tc:	addq.l	#1,_n_tc\n"
"	move.l	_old_tc,-(%sp)\n"
"	rts\n"
"_h_timv:	addq.l	#1,_n_timv\n"
"	move.l	_old_timv,-(%sp)\n"
"	rts\n"
"_h_but:	addq.l	#1,_n_but\n"
"	or.w	%d0,_but_or+2\n"
"	move.l	_old_but,-(%sp)\n"
"	rts\n"
"_h_mot:	addq.l	#1,_n_mot\n"
"	move.w	%d0,_mot_x+2\n"
"	move.w	%d1,_mot_y+2\n"
"	move.l	_old_mot,-(%sp)\n"
"	rts\n");
extern void h_etv(void), h_vbl(void), h_vblv(void), h_ta(void), h_tc(void), h_timv(void), h_but(void), h_mot(void);

static long hz(void) { return *(volatile long *)0x4BA; }
static long slot;
static long vbl_in(void)
{
	long *q = *(long **)0x456;
	int i, n = *(short *)0x454;
	for (i = 1; i < n; i++)
		if (!q[i]) {
			q[i] = (long)h_vbl;
			slot = i;
			return 0;
		}
	return 0;
}
static long vbl_out(void)
{
	if (slot)
		(*(long **)0x456)[slot] = 0;
	return 0;
}

static void check(const char *what, long n, long lo, long hi)
{
	fprintf(out, "%s %s", n >= lo && n <= hi ? "ok  " : "FAIL", what);
	if (n < lo || n > hi)
		fprintf(out, ": %ld, not %ld to %ld", n, lo, hi);
	fputc('\n', out);
}

static void counts(const char *where, long t)   /* t: 200 Hz ticks gone by */
{
	char b[80];
#define C(n, v, per) sprintf(b, "%s, %s", n, where), check(b, v, t * (per) / 200 * 7 / 10, t * (per) / 200 * 14 / 10 + 3)
	C("etv_timer", n_etv, 50);
	C("the VBL queue", n_vbl, 60);
	C("the VBL vector", n_vblv, 60);
	C("Timer A by Xbtimer, 64 Hz", n_ta, 64);
	C("Timer C's vector", n_tc, 200);
	C("vex_timv", n_timv, 50);
	n_etv = n_vbl = n_vblv = n_ta = n_tc = n_timv = 0;
}

int main(void)
{
	short in[11], h, d, ms;
	long t;
	int i;

	for (i = 0; i < 10; i++)
		in[i] = 1;
	in[10] = 2;
	appl_init();
	if (!(out = fopen("HOOK68K.OUT", "w")))
		return 1;
	vh = graf_handle(&d, &d, &d, &d);
	v_opnvwk(in, &vh, vwork);

	old_etv = (long)Setexc(0x100, h_etv);
	old_vblv = (long)Setexc(28, h_vblv);
	old_tc = (long)Setexc(69, h_tc);
	Supexec(vbl_in);
	Xbtimer(0, 7, 192, h_ta);
	vex_timv(vh, (void *)h_timv, (void *)&old_timv, &ms);
	vex_butv(vh, (void *)h_but, (void *)&old_but);
	vex_motv(vh, (void *)h_mot, (void *)&old_mot);
	n_etv = n_vbl = n_vblv = n_ta = n_tc = n_timv = 0;
	check("vex_timv's milliseconds", ms, 20, 20);

	t = Supexec(hz);
	evnt_timer(1000);
	t = Supexec(hz) - t;
	check("evnt_timer(1000)", t, 190, 240);
	counts("while the AES waits", t);
	t = Supexec(hz);
	while (Supexec(hz) < t + 200)
		;
	counts("in a loop", 200);
	n_vbl = 0;
	for (i = 0; i < 20; i++)
		Vsync();
	check("Vsync, 20 times", n_vbl, 15, 45);

	h = Fopen("HOOK68K.MOU", 0);
	if (h > 0) {
		short msg[8], mx, my, mb, ks, kr, br;
		Fclose(h);
		fflush(out);
		for (i = 0; i < 100 && !(n_but >= 2 && n_mot); i++)
			evnt_multi(MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, 100, &mx, &my, &mb, &ks, &kr, &br);
		check("vex_butv, down and up", n_but, 2, 20);
		check("its button", but_or, 1, 1);
		check("vex_motv", n_mot, 1, 10000);
		graf_mkstate(&mx, &my, &mb, &ks);
		check("its position", labs(mx - mot_x) + labs(my - mot_y), 0, 2);
	}

	Xbtimer(0, 0, 0, h_ta);
	Jdisint(13);
	Supexec(vbl_out);
	(void)Setexc(69, old_tc);
	(void)Setexc(28, old_vblv);
	(void)Setexc(0x100, old_etv);
	vex_timv(vh, (void *)old_timv, (void *)&t, &ms);
	vex_butv(vh, (void *)old_but, (void *)&t);
	vex_motv(vh, (void *)old_mot, (void *)&t);
	n_etv = 0;
	evnt_timer(200);
	check("after taking them out", n_etv, 0, 0);
	v_clsvwk(vh);
	fclose(out);
	appl_exit();
	return 0;
}
