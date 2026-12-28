/* EXTTEST.EXE: a 32-bit program for DOS/4GW (or any extender on DPMI), for
 * tests/dos.sh: wcl386 -bt=dos -l=dos4g exttest.c. The output is DOSBox's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <conio.h>
#include <i86.h>
#include <process.h>

static volatile int ticks, mine;
static void (__interrupt __far *old)();
static void __interrupt __far tick(void) { ticks++; _chain_intr(old); }
static void __interrupt __far soft(union INTPACK r) { r.w.ax = r.w.bx * 2; mine++; }
unsigned flags_off(void);               /* pushfd, cli, some work, popfd */
#pragma aux flags_off = "pushfd" "cli" "mov eax, 5" "add eax, 6" "popfd" value [eax];

static struct { long edi, esi, ebp, res, ebx, edx, ecx, eax; short flags, es, ds, fs, gs, ip, cs, sp, ss; } rm;

int main(void)
{
	union REGS r;
	struct SREGS s;
	unsigned long i, t, *big;
	unsigned char *vga = (unsigned char *)0xA0000, *low;
	FILE *f = fopen("OUT.TXT", "w");
	char b[40];

	fprintf(f, "int is %d bytes\n", sizeof(int));
	big = malloc(4L << 20);
	for (i = 0; i < 1L << 20; i++) big[i] = i * 2654435761u;
	for (i = 0; i < 1L << 20 && big[i] == i * 2654435761u; i++) ;
	fprintf(f, "4 MB hold %lu longs\n", i);
	free(big);

	memset(&r, 0, sizeof r); r.w.ax = 0x0100; r.w.bx = 16; int386(0x31, &r, &r);    /* DOS memory */
	low = (unsigned char *)((unsigned long)r.w.ax << 4);
	fprintf(f, "low memory %d\n", r.w.cflag == 0 && low < (unsigned char *)0xA0000);
	strcpy((char *)low, "EXTTEST.TMP");
	memset(&rm, 0, sizeof rm); rm.eax = 0x3C00; rm.ds = (short)((unsigned long)low >> 4);
	segread(&s); memset(&r, 0, sizeof r); r.w.ax = 0x0300; r.w.bx = 0x21; r.x.edi = (unsigned)&rm; s.es = FP_SEG(&rm);
	int386x(0x31, &r, &r, &s);
	rm.ebx = rm.eax & 0xFFFF; i = !(rm.flags & 1); rm.eax = 0x3E00;
	r.w.ax = 0x0300; r.w.bx = 0x21; r.w.cx = 0; r.x.edi = (unsigned)&rm; int386x(0x31, &r, &r, &s);
	fprintf(f, "real-mode call %lu, close %d, delete %d\n", i, !(rm.flags & 1), remove("EXTTEST.TMP"));

	_dos_setvect(0x65, (void (__interrupt __far *)())soft);
	r.w.bx = 21; int386(0x65, &r, &r);
	fprintf(f, "own interrupt %d, called %d\n", r.w.ax, mine);

	old = _dos_getvect(8); _dos_setvect(8, tick);
	r.h.ah = 0; int386(0x1A, &r, &r); t = r.w.dx;
	do { flags_off(); r.h.ah = 0; int386(0x1A, &r, &r); } while ((unsigned short)(r.w.dx - t) < 9);
	_dos_setvect(8, old);
	fprintf(f, "timer %s\n", ticks >= 8 && ticks <= 11 ? "9 ticks" : "wrong");

	i = flags_off();
	t = ticks; _dos_setvect(8, tick); delay(200); _dos_setvect(8, old);
	fprintf(f, "popfd: %lu, the timer goes on %d\n", i, ticks > t);

	fprintf(f, "BIOS data %d columns\n", *(short *)0x44A);
	r.w.ax = 0x13; int386(0x10, &r, &r);
	vga[1000] = 77; i = vga[1000];
	r.w.ax = 3; int386(0x10, &r, &r);
	fprintf(f, "screen memory %lu\n", i);
	r.w.ax = 0x0006; r.w.bx = s.ds; segread(&s); r.w.bx = s.ds; int386(0x31, &r, &r);
	fprintf(f, "flat: base %lx\n", (unsigned long)r.w.cx << 16 | r.w.dx);
	fprintf(f, "float %.5f\n", 355.0 / 113.0);
	sprintf(b, "%s", getenv("COMSPEC") ? "environment" : "no environment"); fprintf(f, "%s\n", b);
	fclose(f);
	return 3;
}
