/* FLOP.PRG for tests/floppy.sh: for each disk in A: reads PATTERN.BIN, copies it
 * to COPY.BIN on the same disk, compares, and asks the XBIOS for the boot
 * sector. Then it waits for another disk. The log is C:\FLOP.LOG. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
static unsigned char a[400000], b[400000];
static FILE *o;
static long whole(const char *n, void *p, long max)
{
	long f = Fopen(n, 0), r;
	if (f < 0) return f;
	r = Fread((short)f, max, p);
	Fclose((short)f);
	return r;
}
int main(void)
{
	char last[16] = "", id[16];
	long t, n, f, r, w[2];
	int disks = 0;
	o = fopen("C:\\FLOP.LOG", "wb");
	setvbuf(o, NULL, _IONBF, 0);
	for (t = 0; t < 400 && disks < 5; t++) {
		memset(id, 0, sizeof id);
		r = whole("A:\\ID.TXT", id, 12);
		if (r <= 0 || !strcmp(id, last)) {
			Fselect(500, 0L, 0L, 0L);
			continue;
		}
		strcpy(last, id);
		disks++;
		n = whole("A:\\PATTERN.BIN", a, sizeof a);
		for (r = 0; r < n && a[r] == (unsigned char)(r * 7 + (r >> 9)); r++) ;
		fprintf(o, "%s: read %s", id, n > 0 && r == n ? "ok" : "BAD");
		f = Fcreate("A:\\COPY.BIN", 0);
		r = f < 0 ? f : Fwrite((short)f, n, a);
		if (f >= 0) Fclose((short)f);
		fprintf(o, ", write %s", r == n ? "ok" : r == -13 ? "protected" : "BAD");
		if (r == n) {
			r = whole("A:\\COPY.BIN", b, sizeof b);
			fprintf(o, ", back %s", r == n && !memcmp(a, b, n) ? "ok" : "BAD");
		}
		r = Floprd(b, 0L, 0, 1, 0, 0, 1);
		fprintf(o, ", boot sector %s", r == 0 && b[11] == 0 && b[12] == 2 ? "ok" : "BAD");
		r = Flopver(b, 0L, 0, 1, 79, 1, 9);
		fprintf(o, ", last track %ld", r);
		{ _DISKINFO d; r = Dfree(&d, 1); fprintf(o, ", %ld KB", d.b_total * d.b_clsiz * d.b_secsiz / 1024); }
		fprintf(o, "\n");
	}
	if (whole("A:\\FORMAT.ME", id, 1) == 1) {
		static unsigned char tb[20000];
		long bad = 0;
		for (t = 70; t < 80; t++) for (n = 0; n < 2; n++) if ((r = Flopfmt(tb, 0L, 0, 9, (int)t, (int)n, 1, 0x87654321L, 0xE5E5)) != 0) bad++;
		r = Floprd(b, 0L, 0, 9, 79, 1, 1);
		fprintf(o, "format: %ld bad, reads %ld %02x\n", bad, r, b[511]);
	}
	fprintf(o, "FLOP END\n");
	return 0;
}
