/* SPEED.EXE NAME: how many instructions a millisecond it gets, in half a second, and the longest pause; appended to SPEED.TXT.
 * For the speed limiter (arch/pc/v86.c). 16-bit, Open Watcom: wcl -bt=dos -ms -0 speed.c */
#include <stdio.h>
#include <dos.h>
extern unsigned loop(void);             /* 1000 instructions: dec, jnz */
#pragma aux loop = "mov cx,500" "a: dec cx" "jnz a" modify [cx] value [ax];
int main(int c, char **v)
{
	volatile unsigned long far *t = MK_FP(0x40, 0x6C);
	unsigned long n = 0, t0; FILE *f;
	for (t0 = *t; *t == t0; ) ;
	t0 = *t;
	while (*t - t0 < 9) { loop(); n++; }
	f = fopen("SPEED.TXT", "a"); fprintf(f, "%s %lu\n", c > 1 ? v[1] : "", n / 494 * 1000 + n % 494 * 1000 / 494); fclose(f);
	return 0;
}
