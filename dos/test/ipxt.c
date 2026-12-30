/* IPXT.EXE NAME SECONDS: says hello to everybody by IPX and writes down who is heard, to IPX.TXT. Half of the listening
 * ECBs have a routine to be called. 16-bit, Open Watcom: wcl -bt=dos -ms -0 ipxt.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
typedef unsigned char B; typedef unsigned short W;
#pragma pack(1)
struct ecb { W link[2]; W esr[2]; B busy, code; W sock; B work[16]; B near_[6]; W n; W off, seg, len; };
struct pkt { B head[30]; char text[40]; };
static struct ecb le[6], se; static struct pkt lp[6], sp; static volatile unsigned hits; static B me[10];
static void __far __loadds esr(void) { hits++; }
static void ipx(W f, void *p, W dx, W ax, union REGS *r) { struct SREGS s; segread(&s); s.es = s.ds; r->x.bx = f; r->x.ax = ax; r->x.dx = dx; r->x.si = (W)p; int86x(0x7A, r, r, &s); }
int main(int c, char **v)
{
	volatile unsigned long far *t = MK_FP(0x40, 0x6C); unsigned long t0, last = 0; union REGS r; struct SREGS s; int i, sent = 0, k, nn = 0, bad = 0;
	static struct { char n[12]; unsigned got; } who[8]; FILE *f = fopen("IPX.TXT", "a"); char *name = c > 1 ? v[1] : "A"; int secs = c > 2 ? atoi(v[2]) : 10; W sock = 0x3412;
	segread(&s); r.x.ax = 0x7A00; int86x(0x2F, &r, &r, &s);
	if (r.h.al != 0xFF) { fprintf(f, "%s: no IPX\n", name); fclose(f); return 1; }
	ipx(0, 0, sock, 0, &r); if (r.h.al) { fprintf(f, "%s: open %x\n", name, r.h.al); fclose(f); return 1; }
	ipx(9, me, 0, 0, &r); segread(&s);
	for (i = 0; i < 6; i++) { le[i].sock = sock; le[i].n = 1; le[i].off = (W)&lp[i]; le[i].seg = s.ds; le[i].len = sizeof lp[i]; if (i & 1) { le[i].esr[0] = FP_OFF(esr); le[i].esr[1] = FP_SEG(esr); } ipx(4, &le[i], 0, 0, &r); }
	for (t0 = *t; *t - t0 < secs * 18L; ) {
		ipx(10, 0, 0, 0, &r);
		if (*t - last >= 3 && !se.busy) {
			last = *t; memset(&sp, 0, sizeof sp); memset(sp.head + 10, 0xFF, 6); *(W *)(sp.head + 16) = sock; sprintf(sp.text, "%s %d", name, sent++);
			se.sock = sock; memset(se.near_, 0xFF, 6); se.n = 1; se.off = (W)&sp; se.seg = s.ds; se.len = sizeof sp; ipx(3, &se, 0, 0, &r);
		}
		for (i = 0; i < 6; i++) if (!le[i].busy) {
			char n[12]; int num = -1;
			if (le[i].code || sscanf(lp[i].text, "%11s %d", n, &num) != 2) bad++;
			else { for (k = 0; k < nn && strcmp(who[k].n, n); k++) ; if (k < 8) { if (k == nn) strcpy(who[nn++].n, n); who[k].got++; } }
			memset(&lp[i], 0, sizeof lp[i]); ipx(4, &le[i], 0, 0, &r);
		}
	}
	fprintf(f, "%s: node %02x%02x%02x%02x%02x%02x, sent %d, bad %d, called %u, heard", name, me[4], me[5], me[6], me[7], me[8], me[9], sent, bad, hits);
	for (k = 0; k < nn; k++) fprintf(f, " %s %u", who[k].n, who[k].got);
	fprintf(f, "\n"); fclose(f); ipx(1, 0, sock, 0, &r);
	return 0;
}
