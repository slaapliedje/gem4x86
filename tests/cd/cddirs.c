/* CDDIRS.PRG: a CD's folders in an order in which GEMDOS has read some of them before it knew them (tests/cd.sh) */
#include <stdio.h>
#include <string.h>
#include <osbind.h>

int main(void)
{
	int n = 0, l, s, h;
	long drives = Drvmap(), d;
	char p[40], b[4];
	_DTA dta;
	Fsetdta(&dta);
	for (d = 25; d > 2 && !(drives >> d & 1); d--) ;
	for (l = 'F'; l >= 'A'; l--) {
		sprintf(p, "%c:\\%c\\*.*", (int)d + 'A', l);
		n += Fsfirst(p, 0x10) == 0;
	}
	for (l = 'F'; l >= 'A'; l--)
		for (s = 2; s; s--) {
			sprintf(p, "%c:\\%c\\SUB%d\\FILE.TXT", (int)d + 'A', l, s);
			memset(b, 0, 4);
			if ((h = Fopen(p, 0)) >= 0) {
				Fread(h, 2L, b);
				Fclose(h);
				n += b[0] == l && b[1] == '0' + s;
			}
		}
	for (l = 'A'; l <= 'F'; l++) {
		sprintf(p, "%c:\\%c\\SUB1\\*.*", (int)d + 'A', l);
		n += Fsfirst(p, 0) == 0 && !strcmp(dta.dta_name, "FILE.TXT");
	}
	h = Fcreate("C:\\CDD.LOG", 0);
	sprintf(p, "%d of 24", n);
	Fwrite(h, strlen(p), p);
	Fclose(h);
	return 0;
}
