/* JOY.EXE: the joystick as programs read it, appended to JOY.TXT: by counting, by the timer, by the BIOS. 16-bit, Open Watcom: wcl -bt=dos -ms -0 joy.c */
#include <stdio.h>
#include <dos.h>
#include <conio.h>
static unsigned timer(void) { unsigned v; outp(0x43, 0); v = inp(0x40); return v | inp(0x40) << 8; }
int main(int c, char **v)
{
	unsigned n[4], t[4], i, k, b, s; union REGS r;
	FILE *f = fopen("JOY.TXT", "a");
	for (k = 0; k < 4; k++) n[k] = t[k] = 0;
	for (i = 0; i < 3; i++) { outp(0x201, 0); while (inp(0x201) & 7) ; }
	outp(0x201, 0);
	for (i = 1; i < 5000 && ((b = inp(0x201)) & 7); i++)
		for (k = 0; k < 4; k++) if (b >> k & 1) n[k] = i;
	for (i = 0; i < 4; i++) {               /* the first ones tell the system how we do it */
		s = timer(); outp(0x201, 0);
		for (k = 0; k < 4; k++) t[k] = 0;
		for (;;) { unsigned d; b = inp(0x201); d = s - timer(); for (k = 0; k < 4; k++) if (b >> k & 1) t[k] = d; if (!(b & 7) || d > 20000) break; }
	}
	fprintf(f, "%s: counted %u %u %u %u, timed %u %u %u %u, buttons %x", c > 1 ? v[1] : "", n[0], n[1], n[2], n[3], t[0], t[1], t[2], t[3], inp(0x201) >> 4);
	r.h.ah = 0x84; r.x.dx = 1; int86(0x15, &r, &r); fprintf(f, ", BIOS %u %u %u %u", r.x.ax, r.x.bx, r.x.cx, r.x.dx);
	r.h.ah = 0x84; r.x.dx = 0; int86(0x15, &r, &r); fprintf(f, " %x\n", r.h.al >> 4); fclose(f);
	return 0;
}
