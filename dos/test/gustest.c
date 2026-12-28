/* GUSTEST.EXE: an UltraSound as games use it: found by ULTRASND, its memory by hand and by DMA, the
 * interrupts of DMA and timer, and three tones, for a recording. Results in GUS.TXT. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dos.h>
#include <conio.h>
#include <malloc.h>
static union REGS r;
static unsigned long now(void) { r.h.ah = 0; int86(0x1A, &r, &r); return (unsigned long)r.w.cx << 16 | r.w.dx; }
static void rest(int t) { unsigned long s = now(); while (now() - s < t); }
static int P, D, Q, D2, Q2;
static void w8(int g, int v) { outp(P + 0x103, g); outp(P + 0x105, v); }
static void w16(int g, unsigned v) { outp(P + 0x103, g); outpw(P + 0x104, v); }
static int r8(int g) { outp(P + 0x103, g); return inp(P + 0x105); }
static void at(unsigned long a) { w16(0x43, (unsigned)a); w8(0x44, (int)(a >> 16)); }
static void poke(unsigned long a, int v) { at(a); outp(P + 0x107, v); }
static int peek(unsigned long a) { at(a); return inp(P + 0x107); }
static void slow(void) { int i; for (i = 0; i < 40; i++) inp(P + 0x107); }
static volatile int dmas, timers, others;
static void __interrupt __far irq(void)
{
	int s, n = 0;
	while ((s = inp(P + 6)) != 0 && n++ < 20) {
		if (s & 0x80) { r8(0x41); dmas++; }
		if (s & 4) { w8(0x45, 0); w8(0x45, 4); timers++; }
		if (s & 0x60) { r8(0x8F); others++; }
	}
	outp(0x20, 0x20);
}
static signed char far *b;
static int upload(unsigned long to, unsigned n)
{
	unsigned long a = ((unsigned long)FP_SEG(b) << 4) + FP_OFF(b), t; int c = D & 3, was = dmas;
	unsigned w = (unsigned)(a >> 1), k = n / 2 - 1;
	static int page[4] = { 0x8F, 0x8B, 0x89, 0x8A };
	outp(0xD4, 4 | c); outp(0xD6, 0x48 | c); outp(0xD8, 0);
	outp(0xC0 + 4 * c, w & 255); outp(0xC0 + 4 * c, w >> 8); outp(page[c], (int)(a >> 16));
	outp(0xC2 + 4 * c, k & 255); outp(0xC2 + 4 * c, k >> 8); outp(0xD4, c);
	r8(0x41); w16(0x42, (unsigned)(to >> 5)); w8(0x41, 0x25);       /* 16-bit channel, 8-bit data, interrupt */
	t = now(); while (dmas == was && now() - t < 18);
	return dmas != was;
}
static void tone(int v, unsigned fc, int pan)
{
	unsigned long s = 0x8000L, e = 0x8000L + 64;
	outp(P + 0x102, v);
	w8(0, 3); w8(0x0D, 3); slow();
	w16(1, fc); w8(0x0C, pan);
	w16(2, (unsigned)(s >> 7)); w16(3, (unsigned)(s << 9));
	w16(4, (unsigned)(e >> 7)); w16(5, (unsigned)(e << 9));
	w16(0x0A, (unsigned)(s >> 7)); w16(0x0B, (unsigned)(s << 9));
	w16(9, 0xE000);
	w8(0, 8); slow(); w8(0, 8);                                     /* it goes round */
}
static void off(int v) { outp(P + 0x102, v); w16(9, 0); w8(0, 3); slow(); w8(0, 3); }
int main(void)
{
	char *e = getenv("ULTRASND"); int i, ok; unsigned long t; FILE *f = fopen("GUS.TXT", "w"); char far *raw;
	void (__interrupt __far *old)(void);
	if (!e || sscanf(e, "%x,%d,%d,%d,%d", &P, &D, &D2, &Q, &Q2) != 5) { fprintf(f, "no ULTRASND\n"); fclose(f); return 1; }
	setvbuf(f, NULL, _IONBF, 0);
	w8(0x4C, 0); rest(1); i = r8(0x4C) & 7; w8(0x4C, 1); rest(1);
	fprintf(f, "reset %s\n", i == 0 && (r8(0x4C) & 7) == 1 ? "ok" : "FAIL");
	poke(0, 0xAA); poke(0x10000L, 0x55); poke(0x60000L, 0x33);
	fprintf(f, "memory %s\n", peek(0) == 0xAA && peek(0x10000L) == 0x55 && peek(0x60000L) == 0x33 ? "ok" : "FAIL");
	old = _dos_getvect(8 + Q); _dos_setvect(8 + Q, irq);
	outp(0x21, inp(0x21) & ~(1 << Q));
	{ static char qs[] = { 0,0,1,3,0,2,0,4,0,1,0,5,6,0,0,7 }, ds[] = { 0,1,0,2,0,3,4,5 };
	outp(P, 0x0B); outp(P + 0xB, 0x40 | ds[D]); outp(P, 0x4B); outp(P + 0xB, 0x40 | qs[Q]); outp(P, 0x0B); }
	w8(0x4C, 7); w8(0x0E, 0xCD);                                    /* the DAC, interrupts, 14 voices: 44100 Hz */
	raw = _fmalloc(40000u); b = (signed char far *)raw;
	{ unsigned long a = ((unsigned long)FP_SEG(b) << 4) + FP_OFF(b); a = (a + 15) & ~15L; if ((a ^ (a + 16383)) >> 17) a = (a + 0x1FFFF) & ~0x1FFFFL; b = MK_FP((unsigned)(a >> 4), 0); }
	for (i = 0; i < 16384; i++) b[i] = (signed char)(i * 7 + (i >> 8));
	ok = upload(0x20000L, 16384);
	fprintf(f, "DMA interrupt %s\n", ok ? "ok" : "FAIL");
	for (i = 0, ok = 1; i < 16384; i += 37) if ((signed char)peek(0x20000L + i) != b[i]) { ok = 0; break; }
	fprintf(f, "DMA data %s\n", ok ? "ok" : "FAIL");
	for (i = 0; i <= 64; i++) poke(0x8000L + i, (int)(100 * sin(i * 3.14159265 * 2 / 64)));
	w8(0x46, 256 - 125); w8(0x45, 4); outp(P + 8, 4); outp(P + 9, 1);        /* timer 1: 125 x 80 us */
	t = now(); while (now() == t); t = now(); i = timers; while (now() - t < 18); i = timers - i;
	w8(0x45, 0); outp(P + 8, 4); outp(P + 9, 0x80);
	fprintf(f, "timer %s\n", i > 60 && i < 110 ? "ok" : "FAIL"); printf("%d in a second\n", i);
	outp(P, 0x09);                                                  /* its output on */
	tone(0, 654, 7); rest(9); off(0); rest(4);                      /* 64 samples at 44100 * 654/1024: 440 Hz */
	tone(0, 1486, 0); rest(9); off(0); rest(4);                     /* 1000 Hz on the left */
	tone(0, 1486, 15); tone(1, 2972, 15); rest(9); off(0); off(1);  /* and with 2000 on the right */
	w8(0x4C, 0); outp(0x21, inp(0x21) | 1 << Q); _dos_setvect(8 + Q, old);
	fprintf(f, "others %d\nend\n", others); fclose(f); printf("GUS END\n");
	return 0;
}
