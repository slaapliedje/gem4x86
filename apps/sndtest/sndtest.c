/* SNDTEST: plays tones of known pitch through each way to make a sound.
 * tests/sound.py records what the card plays and measures them. The same
 * source builds for the 68000 (m68k/test), where 16-bit samples and Dosound's
 * lists are bytes in the program's own order. */
#include <stdio.h>
#include <stdlib.h>
#include <osbind.h>
#include <mint/cookie.h>
#include <mint/falcon.h>

static long ticks(void) { return *(volatile long *)0x4BA; }
static long now(void) { return Supexec(ticks); }
static void rest(int ms) { long t = now() + ms / 5; while (now() < t) ; }

/* sin(2 pi hz i / rate) * amp, near enough (Bhaskara's formula), without an FPU */
static int wave(int amp, long hz, long i, long rate)
{
	long x = hz * i % rate * 8192 / rate, t, y;
	int neg = x >= 4096;
	x &= 4095;
	t = x * (4096 - x) >> 8;
	y = amp * 4L * t / ((5 * 65536L - 4 * t) / 4);
	return (int)(neg ? -y : y);
}

static unsigned char list[] = {         /* 440 Hz on channel A for half a second */
	0, 284 & 255, 1, 284 >> 8, 7, 0x3E, 8, 13, 0xFF, 25, 8, 0, 0xFF, 0 };
static short s16[2 * 24585];
static signed char s8[2 * 25033];

#ifdef __m68k__
/* The 68000 build pokes the chips themselves: the sound chip, and the STE's
 * playback, whose Timer A interrupt at each buffer's end ends the loop. */
#define B(a) (*(volatile unsigned char *)(a))
static volatile int passes;
static long chip_a, chip_v;
static long chip(void) { B(0xFFFF8800L) = chip_a; B(0xFFFF8802L) = chip_v; return B(0xFFFF8800L); }
static long psg(int r, int v) { chip_a = r; chip_v = v; return Supexec(chip); }

static void __attribute__((interrupt)) pass_end(void)
{
	passes++;
	B(0xFFFF8901L) = passes < 2;            /* one more, then none */
	B(0xFFFFFA0FL) = (unsigned char)~0x20;
}

static long ste(void)
{
	long a = (long)s8, e = a + 2 * (25033 / 4);
	B(0xFFFF8903L) = a >> 16; B(0xFFFF8905L) = a >> 8; B(0xFFFF8907L) = a;
	B(0xFFFF890FL) = e >> 16; B(0xFFFF8911L) = e >> 8; B(0xFFFF8913L) = e;
	B(0xFFFF8921L) = 2;
	B(0xFFFF8901L) = 3;
	return 0;
}
static long ste_state(void) { return B(0xFFFF8901L); }
#endif

int main(void)
{
	long snd = 0, t, i;
	SndBufPtr p;

	Getcookie(0x5F534E44L, &snd);           /* _SND */
	printf("SND cookie %lx\r\n", snd);
	if (!(snd & 4)) {
		printf("SND END (no card)\r\n");
		return 1;
	}
	rest(400);
#ifdef __m68k__
	for (i = 0; i < 8; i += 2)
		psg(list[i], list[i + 1]);
	printf("SND chip %s\r\n", psg(8, 13) == 13 ? "ok" : "wrong");
	rest(520);
	psg(8, 0);
#else
	Dosound(list);
	while (Dosound((char *)-1L)) ;
#endif
	rest(300);

	t = Locksnd();
	i = Locksnd();
	printf("SND lock %ld %ld", t, i);
	t = Unlocksnd();
	i = Unlocksnd();
	printf(" %ld %ld\r\n", t, i);
	(void)Locksnd();

	/* 16-bit stereo at 24585 Hz, 1000 Hz left and 1500 right, one second in a loop */
	for (i = 0; i < 24585; i++) {
		s16[2 * i] = (short)wave(16000, 1000, i, 24585);
		s16[2 * i + 1] = (short)wave(16000, 1500, i, 24585);
	}
	Setmode(MODE_STEREO16);
	Settracks(0, 0);
	Setmontracks(0);
	Devconnect(DMAPLAY, DAC, CLK25M, CLK25K, NO_SHAKE);
	Setbuffer(SR_PLAY, s16, s16 + 2 * 24585);
	Buffoper(SB_PLA_ENA | SB_PLA_RPT);
	rest(1500);
	Buffptr(&p);
	i = (long)(p.play - (char *)s16);
	printf("SND position %s\r\n", i > 40000 && i < 60000 ? "ok" : "wrong");
	Buffoper(0);
	rest(300);

	/* 8-bit mono at 12292 Hz, 700 Hz, once, 6 dB down on the left */
	for (i = 0; i < 12292 / 2; i++)
		s8[i] = (signed char)wave(100, 700, i, 12292);
	Setmode(MODE_MONO);
	Devconnect(DMAPLAY, DAC, CLK25M, CLK12K, NO_SHAKE);
	Setbuffer(SR_PLAY, s8, s8 + 12292 / 2);
	Soundcmd(LTATTEN, 4 << 4);
	t = now();
	Buffoper(SB_PLA_ENA);
	while (Buffoper(-1) & SB_PLA_ENA) ;
	t = (now() - t) * 5;
	printf("SND once %s\r\n", t > 400 && t < 600 ? "ok" : "wrong");
	Soundcmd(LTATTEN, 0);
	rest(300);

	/* 8-bit stereo at the STE's 25033 Hz: 2000 Hz, only on the right */
	for (i = 0; i < 25033 / 2; i++) {
		s8[2 * i] = 0;
		s8[2 * i + 1] = (signed char)wave(100, 2000, i, 25033);
	}
#ifdef __m68k__
	Xbtimer(0, 8, 1, pass_end);
	Supexec(ste);
	rest(800);
	printf("SND passes %d, playing %ld %s\r\n", passes, Supexec(ste_state), passes == 2 && !Supexec(ste_state) ? "ok" : "wrong");
#else
	Setmode(MODE_STEREO8);
	Soundcmd(SETPRESCALE, PRE320);
	Devconnect(DMAPLAY, DAC, CLK25M, CLKOLD, NO_SHAKE);
	Setbuffer(SR_PLAY, s8, s8 + 2 * (25033 / 2));
	Buffoper(SB_PLA_ENA);
	rest(800);
#endif
	Unlocksnd();
	(void)Cconout(7);                       /* the bell */
	rest(1000);
	printf("SND END\r\n");
	return 0;
}
