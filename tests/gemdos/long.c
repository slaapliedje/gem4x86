/* LONG.PRG: long file names, random calls on the drives of OPS.CFG ("seed calls drives"), against a book kept here: files
 * and folders in x:\Long Names made, renamed, deleted, written to; then listed with Dreaddir. LONG.LOG has what differs, and
 * at the end each drive's names, for the test to compare with mtools'. */
#include <osbind.h>
#include <mintbind.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define N 150
static struct { char name[90]; long size; int dir; } f[N];
static int n, bad;
static unsigned long rs;
static FILE *lg;
static unsigned rnd(unsigned k) { rs ^= rs << 13; rs &= 0xFFFFFFFF; rs ^= rs >> 17; rs ^= rs << 5; rs &= 0xFFFFFFFF; return (unsigned)(rs % k); }
static void wrong(const char *what, const char *name, long r) { if (bad++ < 40) fprintf(lg, "FAIL %s [%s] %ld\n", what, name, r); }

static int find(const char *s) { for (int i = 0; i < n; i++) if (!strcasecmp(f[i].name, s)) return i; return -1; }
static void make_name(char *s)
{
	static const char c[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789  ..--__+,;=[]()&%$#@!~'`{}^";
	do {
		int l = rnd(4) ? 1 + rnd(14) : 1 + rnd(80);
		if (!rnd(6)) {                          /* many that begin alike */
			strcpy(s, "Unreal Tournament ");
			sprintf(s + strlen(s), "%u.%s", rnd(400), rnd(2) ? "unr" : "Config");
			continue;
		}
		for (int i = 0; i < l; i++)
			s[i] = c[rnd(sizeof c - 1)];
		s[l] = 0;
		if (rnd(2) && l < 70)
			strcat(s, rnd(2) ? ".txt" : ".U");
	} while (s[0] == ' ' || s[0] == '.' || s[strlen(s) - 1] == ' ' || s[strlen(s) - 1] == '.' || find(s) >= 0);
}

static void list(char d, int last)
{
	char path[40], buf[300];
	static char seen[N];
	long h, r, xr;
	unsigned short x[26];                   /* MiNT's XATTR: the size at 16, the attributes at 40 */
	int k = 0;
	memset(seen, 0, sizeof seen);
	sprintf(path, "%c:\\Long Names", d);
	h = Dopendir(path, 0);
	if (h < 0) { wrong("Dopendir", path, h); return; }
	while ((r = Dxreaddir(sizeof buf, h, buf, x, &xr)) == 0) {
		char *s = buf + 4;
		if (!strcmp(s, ".") || !strcmp(s, "..")) continue;
		int i = find(s);
		if (i < 0 || strcmp(f[i].name, s) || seen[i]) { wrong("listed", s, i); continue; }
		seen[i] = 1;
		k++;
		if (f[i].dir ? !(x[20] & 16) : *(long *)(x + 8) != f[i].size) wrong("size or kind", s, *(long *)(x + 8));
		if (last) fprintf(lg, "%c %s\n", d, s);
	}
	if (r != -49) wrong("Dreaddir", path, r);
	Dclosedir(h);
	if (k != n) wrong("how many", path, k);
}

int main(void)
{
	char dr[10] = "C", a[200], b[200], s[100];
	static char junk[3000];
	int calls = 100;
	long r;
	FILE *c = fopen("OPS.CFG", "r");
	rs = 1;
	if (c) { fscanf(c, "%lu %d %9s", &rs, &calls, dr); fclose(c); }
	rs = rs * 77777 + 1;
	lg = fopen("LONG.LOG", "w");
	Pdomain(1);
	for (char *d = dr; *d; d++) {
		n = 0;
		sprintf(a, "%c:\\Long Names", *d);
		if ((r = Dcreate(a)) < 0) wrong("Dcreate", a, r);
		if (Dcreate(strupr(a)) >= 0) wrong("made twice", a, 0);
		for (int k = 0; k < calls; k++) {
			int op = rnd(10), i = n ? rnd(n) : 0;
			if (!n || (op < 5 && n < N)) {
				make_name(s);
				sprintf(a, "%c:\\Long Names\\%s", *d, s);
				if (!rnd(5)) {
					if ((r = Dcreate(a)) < 0) { wrong("Dcreate", s, r); continue; }
					f[n].dir = 1; f[n].size = 0;
				} else {
					if ((r = Fcreate(a, 0)) < 0) { wrong("Fcreate", s, r); continue; }
					f[n].dir = 0; f[n].size = rnd(sizeof junk);
					Fwrite((short)r, f[n].size, junk);
					Fclose((short)r);
				}
				strcpy(f[n++].name, s);
				continue;
			}
			sprintf(a, "%c:/long names/%s", *d, f[i].name);
			if (rnd(2)) strupr(a);                  /* case doesn't count */
			if (op < 7) {
				r = f[i].dir ? Ddelete(a) : Fdelete(a);
				if (r < 0) wrong("delete", f[i].name, r);
				else f[i] = f[--n];
			} else if (op < 9) {
				if (rnd(5)) make_name(s);
				else { strcpy(s, f[i].name); for (char *p = s; *p; p++) if (rnd(2)) *p = isupper(*p) ? tolower(*p) : toupper(*p); }
				sprintf(b, "%c:\\Long Names\\%s", *d, s);
				if ((r = Frename(0, a, b)) < 0) { wrong("Frename", a, r); wrong("  to", s, r); }
				else strcpy(f[i].name, s);
			} else if (!f[i].dir) {
				r = Fopen(a, 2);
				if (r < 0) wrong("Fopen", f[i].name, r);
				else {
					if (Fseek(0L, (short)r, 2) != f[i].size) wrong("length", f[i].name, f[i].size);
					Fwrite((short)r, 100L, junk);
					f[i].size += 100;
					Fclose((short)r);
				}
				sprintf(b, "%c:\\Long Names\\%s", *d, f[rnd(n)].name);
				if (Fopen(strcat(b, "x"), 0) >= 0) wrong("a file that is not there", b, 0);
			}
			if (k % 50 == 49) list(*d, 0);
		}
		list(*d, 1);
	}
	/* what others see: 8 and 3, and long names still find their file */
	Pdomain(0);
	sprintf(a, "%c:\\Long Names\\A rather long name.text", dr[0]);
	Pdomain(1); r = Fcreate(a, 0); if (r >= 0) Fclose((short)r); Pdomain(0);
	_DTA t; Fsetdta(&t);
	sprintf(b, "%c:\\LONGNA~1\\ARATHE~1.TEX", dr[0]);
	if ((r = Fsfirst(b, 0)) < 0 || strcmp(t.dta_name, "ARATHE~1.TEX")) wrong("its short name", b, r);
	if ((r = Fopen(a, 0)) < 0) wrong("its long name", a, r); else Fclose((short)r);
	sprintf(b, "%c:\\averylongname.text", dr[0]);
	if ((r = Fcreate(b, 0)) < 0) wrong("cut to 8 and 3", b, r); else Fclose((short)r);
	sprintf(b, "%c:\\AVERYLON.TEX", dr[0]);
	if ((r = Fdelete(b)) < 0) wrong("found cut", b, r);
	Pdomain(1); Fdelete(a);
	fprintf(lg, "END %d\n", bad);
	fclose(lg);
	Cconws("LONG END\r\n");
	return bad;
}
