/* CDTEST.PRG for tests/cd.sh: every file of the CD in F: (or where it is), its
 * name, size and a sum, to C:\CD.LOG; once for each disc that is put in. Then a
 * program is started from it, and it is tried to write there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#ifdef __x86_64__
#define HELLO64 1
#else
#define HELLO64 0
#endif
#include "../../include/tos/cdimage.h"
extern long __x86_trap14(long op, ...);
static FILE *o;
static char *buf;
static long nf, nd;
static char drv;
static void walk(char *path)
{
	_DTA d, *old = Fgetdta();
	char *e = path + strlen(path);
	long r, sum, k, all, i;
	strcpy(e, "*.*");
	Fsetdta(&d);
	for (r = Fsfirst(path, 0x17); r == 0; r = Fsnext()) {
		if (d.dta_name[0] == '.') continue;
		strcpy(e, d.dta_name);
		if (d.dta_attribute & 0x10) {
			nd++;
			strcat(e, "\\");
			walk(path);
		} else {
			long f = Fopen(path, 0);
			nf++;
			for (sum = all = 0; f >= 0 && (k = Fread((short)f, 50000, buf)) > 0; all += k)
				for (i = 0; i < k; i++) sum = sum * 31 + (unsigned char)buf[i];
			if (f >= 0) Fclose((short)f);
			fprintf(o, "%s %ld %08lx %s\n", path + 3, all, sum & 0xFFFFFFFFL, f < 0 ? "NOT OPENED" : all != d.dta_size ? "SHORT" : "ok");
		}
		*e = 0;
	}
	Fsetdta(old);
	*e = 0;
}
/* The same by Dreaddir, for a program that knows long names */
static void walk_long(char *path)
{
	char b[300], *e = path + strlen(path);
	long h = Dopendir(path, 0);
	if (h < 0) { fprintf(o, "Dopendir %s %ld\n", path, h); return; }
	while (Dreaddir(sizeof b, h, b) == 0) {
		unsigned short x[26];
		if (b[4] == '.') continue;
		sprintf(e, "%s", b + 4);
		long r = Fxattr(0, path, x);
		if (r < 0) fprintf(o, "Fxattr %s %ld\n", path, r);
		else if (x[20] & 16) { strcat(e, "\\"); walk_long(path); }
		else {
			long f = Fopen(path, 0), n = f < 0 ? -1 : Fseek(0L, (short)f, 2);
			if (f >= 0) Fclose((short)f);
			fprintf(o, "%s %ld long\n", path + 3, n);
		}
	}
	*e = 0;
	Dclosedir(h);
}
int main(void)
{
	char path[300], id[32], last[32] = "";
	int discs = 0;
	buf = malloc(50000);
	o = fopen("C:\\CD.LOG", "wb");
	fprintf(o, "drives %lx\n", (long)Drvmap());
#ifdef IMAGES                           /* one after the other; without a drive the first one again, else its own disc */
	static const char *const im[3] = { "C:\\I\\DEEP\\ONE.BIN", "C:\\I\\TWO.ISO", "C:\\I\\DEEP\\ONE.BIN" };
	int real = (int)__x86_trap14(X_CDIMAGE, 0L, 0L), at = -1;
	fprintf(o, "drive %d\n", real);
	fprintf(o, "missing %ld\n", __x86_trap14(X_CDIMAGE, 1L, "C:\\I\\NONE.ISO"));
	fprintf(o, "no image %ld\n", __x86_trap14(X_CDIMAGE, 1L, "C:\\I\\NOISE.BIN"));
	fprintf(o, "in %ld\n", __x86_trap14(X_CDIMAGE, 1L, im[0]));
	at = 0;
#endif
	for (drv = 'Z'; drv > 'C' && !(Drvmap() & (1L << (drv - 'A'))); drv--) ;
	for (int t = 0; t < 300 && discs < 3; t++) {
		long f, r = -1;
#ifdef IMAGES
		if (at < discs) {
			at = discs;
			r = at == 2 && real ? __x86_trap14(X_CDIMAGE, 2L, 0L) : __x86_trap14(X_CDIMAGE, 1L, im[at]);
			fprintf(o, "change %ld, now %ld\n", r, __x86_trap14(X_CDIMAGE, 0L, 0L));
			r = -1;
		}
#endif
		memset(id, 0, sizeof id);
		sprintf(path, "%c:\\ID.TXT", drv);
		if ((f = Fopen(path, 0)) >= 0) { r = Fread((short)f, 20, id); Fclose((short)f); }
		if (r <= 0 || !strcmp(id, last)) { Fselect(500, 0L, 0L, 0L); continue; }
		strcpy(last, id);
		discs++;
		fprintf(o, "DISC %s", id);
		nf = nd = 0;
		sprintf(path, "%c:\\", drv);
		walk(path);
		Pdomain(1);
		sprintf(path, "%c:\\", drv);
		walk_long(path);
		Pdomain(0);
		sprintf(path, "%c:\\", drv);
		fprintf(o, "END %ld files, %ld folders\n", nf, nd);
		sprintf(path, HELLO64 ? "%c:\\PROG\\HELLO64.PRG" : "%c:\\PROG\\HELLO.PRG", drv);
		r = Pexec(0, path, "", 0L);
		fprintf(o, "start %ld\n", r);
		sprintf(path, "%c:\\NEW.TXT", drv);
		r = Fcreate(path, 0);
		fprintf(o, "create %ld\n", r);
		if (r >= 0) Fclose((short)r);
		{ _DISKINFO i; r = Dfree(&i, drv - 'A' + 1); fprintf(o, "free %ld of %ld KB\n", r ? r : i.b_free, i.b_total * i.b_clsiz * i.b_secsiz / 1024); }
	}
	fprintf(o, "CD END\n");
	fclose(o);
	return 0;
}
