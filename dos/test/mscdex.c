/* MSCDEX.EXE: what a game asks of the CD drive (dos/cdrom.c), and two sound tracks, for tests/dos.sh */
#include <stdio.h>
#include <string.h>
#include <dos.h>
static union REGS r;
static struct SREGS s;
static int drive;
static FILE *o;
#pragma pack(1)
static struct { unsigned char len, unit, cmd; unsigned status; unsigned char res[8], b[16]; } q;
static unsigned char c[32];
static unsigned long now(void) { r.h.ah = 0; int86(0x1A, &r, &r); return (unsigned long)r.w.cx << 16 | r.w.dx; }
static void rest(int t) { unsigned long a = now(); while (now() - a < t); }
static unsigned ask(int cmd)
{
	q.len = 26; q.cmd = cmd; q.status = 0;
	r.w.ax = 0x1510; r.w.cx = drive; r.w.bx = FP_OFF(&q); segread(&s); s.es = FP_SEG(&q);
	int86x(0x2F, &r, &r, &s);
	return q.status;
}
static unsigned in(int code)
{
	memset(q.b, 0, 16);
	c[0] = code;
	*(void far **)(q.b + 1) = c; *(unsigned *)(q.b + 5) = 12;
	return ask(3);
}
static void red(const char *t, int at) { fprintf(o, "%s %d:%02d:%02d\n", t, c[at + 2], c[at + 1], c[at]); }
static unsigned play(unsigned long at, unsigned long n, int mode)
{
	memset(q.b, 0, 16);
	q.b[0] = mode; *(unsigned long *)(q.b + 1) = at; *(unsigned long *)(q.b + 5) = n;
	return ask(0x84);
}
int main(void)
{
	int i, n, a;
	unsigned long st[5], t;
	o = fopen("C:\\OUT.TXT", "w");
	r.w.ax = 0x1500; r.w.bx = 0; int86(0x2F, &r, &r);
	drive = r.w.cx;
	fprintf(o, "drives %d\n", r.w.bx);
	r.w.ax = 0x150B; r.w.cx = drive; int86(0x2F, &r, &r); fprintf(o, "check %x %d\n", r.w.bx, r.w.ax != 0);
	r.w.ax = 0x150C; int86(0x2F, &r, &r); fprintf(o, "version %x\n", r.w.bx);
	fprintf(o, "status %x", in(6)); fprintf(o, " %x\n", *(unsigned *)(c + 1));
	in(10); a = c[1]; n = c[2]; fprintf(o, "tracks %d to %d\n", a, n); red("end", 3);
	for (i = a; i <= n && i < 5; i++) {
		c[1] = i; fprintf(o, "track %d %x", i, in(11)); fprintf(o, " control %x", c[6]); red("", 2);
		st[i] = *(unsigned long *)(c + 2);
	}
	c[1] = 9; fprintf(o, "track 9 %x\n", in(11));
	/* all of track 2, by block */
	t = ((st[2] >> 16 & 255) * 60 + (st[2] >> 8 & 255)) * 75 + (st[2] & 255) - 150;
	fprintf(o, "play %x\n", play(t, 150, 0));
	rest(12);
	fprintf(o, "position %x", in(12)); fprintf(o, " track %x, %d seconds in it\n", c[2], c[5]);
	rest(33);
	fprintf(o, "over %x\n", in(12));
	/* track 3, by minute, second, frame; stopped and gone on with */
	fprintf(o, "play %x\n", play(st[3], 150, 1));
	rest(14);
	fprintf(o, "stop %x\n", ask(0x85));
	in(15); fprintf(o, "paused %d\n", c[1]);
	rest(18);
	fprintf(o, "resume %x\n", ask(0x88));
	rest(10);
	fprintf(o, "stop %x", ask(0x85)); fprintf(o, " %x\n", ask(0x85));
	fprintf(o, "resume %x\n", ask(0x88));
	fclose(o);
	return 0;
}
