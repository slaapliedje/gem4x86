/* OPS.PRG: some thousand random GEMDOS calls, always the same ones, on two drives; every answer goes to OPS.LOG. The
 * same on two GEMDOSes shows where they differ (tests/gemdos.sh). OPS.CFG: seed, calls, drives. */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>

static unsigned long seed;
static unsigned rnd(unsigned n) { seed = seed * 1103515245u + 12345; return (unsigned)(seed >> 12) % n; }
static FILE *out;
static char drives[8];
static int tell, tame;                   /* tame: not what crashes Atari's GEMDOS (Ddelete of A\\.., a directory moved into itself) */
static void say(const char *what, const char *a, const char *b) { char t[300]; if (tell) { sprintf(t, "%s %s %s\r\n", what, a, b); Cconws(t); } }

static const char *const names[] = { "A.TXT", "B.DAT", "LONGNAME.EXT", "C", "D.X", "E.TXT", "toolongname.text", "F.F.F", "G*.X", "H?.Y", "", ".", "..", "I J", "K.", ".L" };
static const char *const dirs[] = { "DIR1", "DIR2", "SUB", "DEEP", "..", "." };

static unsigned char buf[70000];
static struct { long h; } open_[8];
static void shut(void) { for (int i = 0; tame && i < 8; i++) if (open_[i].h >= 0) { Fclose((short)open_[i].h); open_[i].h = -1; } }        /* ours doesn't delete an open file */

static char *path(char *b)
{
	char *p = b;
	*p = 0;
	if (rnd(3)) p += sprintf(p, "%c:", drives[rnd((unsigned)strlen(drives))]);
	if (rnd(2)) p += sprintf(p, "\\T\\");
	for (int n = (int)rnd(3); n; n--) p += sprintf(p, "%s\\", dirs[rnd(6)]);
	return b;
}
static char *file(char *b) { path(b); strcat(b, names[rnd(8) ? rnd(7) : rnd(tame ? 8 : 16)]); return b; }
static char *dir(char *b) { path(b); strcat(b, dirs[rnd(8) ? rnd(4) : rnd(6)]); return b; }


int main(void)
{
	char a[128], b[128];
	long calls = 3000, r;
	unsigned s = 1;
	FILE *c = fopen("OPS.CFG", "r");
	strcpy(drives, "CD");
	if (c) { fscanf(c, "%u %ld %7s %d", &s, &calls, drives, &tame); fclose(c); }
	seed = s;
	out = fopen("OPS.LOG", "w");
	setvbuf(out, NULL, _IOFBF, 32768);
	if (calls < 0) { calls = -calls; tell = 1; }    /* each call on the console before it is made: which one crashed? */
	for (int i = 0; drives[i]; i++) { sprintf(a, "%c:\\T", drives[i]); Dcreate(a); Dsetdrv(drives[i] - 'A'); Dsetpath("\\T"); }
	for (int i = 0; i < 8; i++) open_[i].h = -1;
	for (long i = 0; i < calls; i++) {
		unsigned k = rnd(8), n = rnd(4) ? rnd(3000) : rnd(sizeof buf), op = rnd(100);
		long h = open_[k].h;
		if (op < 14) {
			if (h >= 0) continue;
			shut(); file(a); r = Fcreate(a, rnd(10) ? 0 : (int)rnd(8));
			fprintf(out, "%ld create %s %s %ld\n", i, a, r < 0 ? "no" : "ok", r < 0 ? r : 0);
			if (r >= 0) open_[k].h = r;
		} else if (op < 26) {
			if (h >= 0) continue;
			int m = (int)rnd(3); file(a); r = Fopen(a, m);
			fprintf(out, "%ld open %s %d %s %ld\n", i, a, m, r < 0 ? "no" : "ok", r < 0 ? r : 0);
			if (r >= 0) open_[k].h = r;
		} else if (op < 36) {
			if (h < 0) continue;
			r = Fclose((short)h); open_[k].h = -1;
			fprintf(out, "%ld close %u %ld\n", i, k, r);
		} else if (op < 52) {
			if (h < 0) continue;
			for (unsigned j = 0; j < n; j++) buf[j] = (unsigned char)(i * 31 + j * 7 + (j >> 8));
			r = Fwrite((short)h, (long)n, buf);
			fprintf(out, "%ld write %u %u %ld\n", i, k, n, r);
			if (!tame && !rnd(3)) {         /* cut it somewhere: it has that length then, and what was before the cut */
				long len = Fseek(0, (short)h, 2), to = len > 0 ? (long)rnd((unsigned)len + 1) : 0, end;
				r = Fcntl((short)h, (long)&to, 0x4604); end = Fseek(0, (short)h, 2);
				fprintf(out, "%ld cut %u %ld %ld %ld %s\n", i, k, len, to, r, len < 0 || end == (r ? len : to) ? "ok" : "WRONG");
			}
		} else if (op < 66) {
			if (h < 0) continue;
			unsigned long x = 0;
			r = Fread((short)h, (long)n, buf);
			for (long j = 0; j < r; j++) x = x * 33 + buf[j];
			fprintf(out, "%ld read %u %u %ld %08lx\n", i, k, n, r, x);
		} else if (op < 74) {
			if (h < 0) continue;
			int how = (int)rnd(3); long w = how == 2 ? -(long)n : how == 1 ? (long)n - 1500 : (long)n;
			r = Fseek(w, (short)h, how);
			fprintf(out, "%ld seek %u %ld %d %ld\n", i, k, w, how, r);
		} else if (op < 79) { shut(); file(a); r = Fdelete(a); fprintf(out, "%ld delete %s %ld\n", i, a, r);
		} else if (op < 83) { dir(a); say("mkdir", a, ""); r = Dcreate(a); fprintf(out, "%ld mkdir %s %ld\n", i, a, r);
		} else if (op < 85) { dir(a); if (tame && a[strlen(a) - 1] == '.') continue; say("rmdir", a, ""); r = Ddelete(a); fprintf(out, "%ld rmdir %s %ld\n", i, a, r);
		} else if (op < 88) { shut(); if (rnd(3)) file(a), file(b); else { dir(a), dir(b); if (tame && (a[strlen(a) - 1] == '.' || b[strlen(b) - 1] == '.' || strchr(b, '\\'))) continue; } say("rename", a, b); r = Frename(0, a, b); fprintf(out, "%ld rename %s %s %ld\n", i, a, b, r);
		} else if (op < 91) {
			dir(a); say("chdir", a, ""); r = Dsetpath(a); b[0] = 0; int d = a[1] == ':' ? a[0] - 'A' + 1 : 0;
			long q = Dgetpath(b, d); fprintf(out, "%ld chdir %s %ld, %ld %s\n", i, a, r, q, b);
		} else if (op < 93) { int d = drives[rnd((unsigned)strlen(drives))] - 'A'; Dsetdrv(d); fprintf(out, "%ld drive %d %ld\n", i, d, (long)Dgetdrv());
		} else if (op < 95) { file(a); int w = (int)rnd(3) == 0, t = (int)rnd(8); r = Fattrib(a, w, t); fprintf(out, "%ld attrib %s %d %d %ld\n", i, a, w, t, r);
		} else if (op < 98) {
			static _DTA d; char l[900]; int at = (int)rnd(3) * 0x10 + (int)rnd(8), m = 0;
			Fsetdta(&d); path(a); strcat(a, rnd(2) ? "*.*" : rnd(2) ? "?.*" : "*.T*"); l[0] = 0;
			long f = r = Fsfirst(a, at);
			char *e = l;
			for (; r == 0; r = Fsnext(), m++) if (e < l + 800) e += sprintf(e, " %s/%x/%ld", d.dta_name, (unsigned char)d.dta_attribute, (long)d.dta_size);
			fprintf(out, "%ld find %s %02x %ld %d %ld%s\n", i, a, at, f, m, r, l);
		} else {
			long f[4]; int d = drives[rnd((unsigned)strlen(drives))] - 'A' + 1;
			r = Dfree(f, d); fprintf(out, "%ld free %d %ld %ld %ld %ld %ld\n", i, d, r, f[0], f[1], f[2], f[3]);
		}
	}
	for (int i = 0; i < 8; i++) if (open_[i].h >= 0) Fclose((short)open_[i].h);
	fprintf(out, "END\n");
	fclose(out);
	Cconws("OPS END\r\n");
	return 0;
}
