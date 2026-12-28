/* XMSTEST.EXE: memory beyond the megabyte for real-mode programs, for tests/dos.sh.
 * wcl -bt=dos -ml -2 xmstest.c; the output is DOSBox's. */
#include <stdio.h>
#include <string.h>
#include <dos.h>
static union REGS r;
static struct SREGS s;
static void (__far *xms)(void);
static struct { unsigned long len; unsigned sh; unsigned long so; unsigned dh; unsigned long d; } mv;
static unsigned rdx; static unsigned char rbl;
static unsigned xcall(unsigned a, unsigned d, void __far *p)
{
	unsigned sg = FP_SEG(p), of = FP_OFF(p), ra, rd; unsigned char bl_;
	_asm {
		push ds
		push si
		mov ax, a
		mov dx, d
		mov si, of
		push seg xms
		pop es
		mov ds, sg
		call dword ptr es:xms
		pop si
		pop ds
		mov ra, ax
		mov rd, dx
		mov bl_, bl
	}
	rdx = rd; rbl = bl_;
	return ra;
}
int main(void)
{
	static char a[512], b[512];
	unsigned h, frame, i; char __far *p;
	FILE *f = fopen("OUT.TXT", "w");
	r.w.ax = 0x4300; int86(0x2F, &r, &r); fprintf(f, "XMS %d\n", r.h.al == 0x80);
	r.w.ax = 0x4310; int86x(0x2F, &r, &r, &s); xms = (void (__far *)(void))MK_FP(s.es, r.w.bx);
	i = xcall(0x0800, 0, 0L); fprintf(f, "a megabyte free %d\n", i >= 1024);
	i = xcall(0x0900, 256, 0L); h = rdx; fprintf(f, "256 KB %d\n", i);
	for (i = 0; i < 512; i++) a[i] = (char)(i * 7);
	mv.len = 512; mv.sh = 0; mv.so = (unsigned long)(void __far *)a; mv.dh = h; mv.d = 200000L;
	i = xcall(0x0B00, 0, &mv); fprintf(f, "there %d", i);
	mv.sh = h; mv.so = 200000L; mv.dh = 0; mv.d = (unsigned long)(void __far *)b;
	i = xcall(0x0B00, 0, &mv); fprintf(f, " and back %d, the same %d\n", i, !memcmp(a, b, 512));
	i = xcall(0x0A00, h, 0L); fprintf(f, "freed %d", i); i = xcall(0x0A00, h, 0L); fprintf(f, ", again %d error %02x\n", i, rbl);
	h = 0; i = 0;
	{ FILE *e = fopen("EMMXXXX0", "rb"); fprintf(f, "EMS %d\n", e != NULL); if (e) fclose(e); }
	r.h.ah = 0x41; int86(0x67, &r, &r); frame = r.w.bx; fprintf(f, "frame %d", r.h.ah);
	r.h.ah = 0x43; r.w.bx = 6; int86(0x67, &r, &r); h = r.w.dx; fprintf(f, ", 6 pages %d\n", r.h.ah);
	p = MK_FP(frame, 0);
	for (i = 0; i < 6; i++) { r.w.ax = 0x4401; r.w.bx = i; r.w.dx = h; int86(0x67, &r, &r); p[16384 + 5] = (char)(65 + i); }
	fprintf(f, "pages: ");
	for (i = 0; i < 6; i++) { r.w.ax = 0x4402; r.w.bx = 5 - i; r.w.dx = h; int86(0x67, &r, &r); fprintf(f, "%c", p[32768L + 5]); }
	r.w.ax = 0x4400; r.w.bx = 6; r.w.dx = h; int86(0x67, &r, &r); fprintf(f, ", a seventh: %02x\n", r.h.ah);
	r.h.ah = 0x45; r.w.dx = h; int86(0x67, &r, &r); fprintf(f, "freed %d\n", r.h.ah);
	fclose(f);
	return 0;
}
