/* FSEL.PRG for tests/xgem.sh: five file selectors (OK at once, a name typed, one
 * clicked, a long one clicked by a program that doesn't know them and by one that
 * does), then a click asked for as "either button". What comes back goes to
 * C:\FSEL.TXT. */
#include <stdio.h>
#include <string.h>
#include <gem.h>
#include <mintbind.h>

int main(void)
{
	char path[256], name[256];
	short b;
	Pdomain(0);
	appl_init();
	FILE *f = fopen("C:\\FSEL.TXT", "w");
	setvbuf(f, NULL, _IONBF, 0);
	strcpy(path, "C:\\APP\\*.*");
	strcpy(name, "UNTITLED.DOC");
	fsel_input(path, name, &b);
	fprintf(f, "as it was [%s] %d\n", name, b);
	name[0] = 0;
	fsel_input(path, name, &b);
	fprintf(f, "typed [%s] %d\n", name, b);
	name[0] = 0;
	fsel_input(path, name, &b);
	fprintf(f, "clicked [%s] %d\n", name, b);
	for (int i = 0; i < 2; i++) {
		Pdomain(i);
		strcpy(path, "C:\\APP\\*.*");
		name[0] = 0;
		fsel_input(path, name, &b);
		fprintf(f, "%s [%s] %d\n", i ? "long" : "short", name, b);
	}
	/* 0x102, 3, 0: not both up. One click must be one event: its release is none. */
	short msg[8], x, y, k, key, n, ev, got = 0;
	fprintf(f, "vq_gdos %s\n", vq_vgdos() == -2 ? "none" : "there");
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);         /* the clicks are ours, wherever they are */
	for (int i = 0; i < 30; i++) {
		ev = evnt_multi(MU_BUTTON | MU_TIMER, 0x102, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, 200,
		                &x, &y, &b, &k, &key, &n);
		got += (ev & MU_BUTTON) != 0;
	}
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
	fprintf(f, "clicks %d\n", got);
	fclose(f);
	appl_exit();
	return 0;
}
