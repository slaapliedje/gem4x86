/* CDIMAGE.PRG: puts the image of a CD (.ISO, .BIN, .IMG, .GOG, or .CUE with sound) into the CD drive, or takes it out again.
 * With a file's name as its argument it does that and only speaks up if it went wrong. Built with -DACC it
 * is the accessory CDIMAGE.ACC. The desktop hears of every change (SH_WDRAW) and shows the drive accordingly. */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include <gem.h>
#include "../../include/tos/cdimage.h"

extern long __x86_trap14(long op, ...);

static void tell(int drive)             /* files on this drive are others: to everybody */
{
	short m[8] = { SH_WDRAW, gl_apid, 0, 0, 0, 0, 0, 0 };
	m[3] = (short)drive;
	shel_write(7, 0, 0, (char *)m, NULL);
}

static int put(const char *path)
{
	char full[300], s[200];
	long r;
	if (path[1] == ':')
		strcpy(full, path);
	else {
		full[0] = (char)('A' + Dgetdrv());
		full[1] = ':';
		Dgetpath(full + 2, 0);
		if (path[0] == '\\')
			full[2] = 0;
		else
			strcat(full, "\\");
		strcat(full, path);
	}
	r = __x86_trap14(X_CDIMAGE, 1L, full);
	if (r > 0) {
		tell((int)r);
		return (int)r;
	}
	sprintf(s, "[1][%s][ OK ]", r == -33 || r == -34 ? "This file is not there." :
	        r == -39 ? "The file lies on the disk|in too many pieces.|Copy it anew." :
	        r == -46 ? "The image must be on a|hard disk drive." :
	        r == -2 ? "This is not the image|of a data CD." :
	        r == -32 || r == X_CDIMAGE ? "This TOS can't do that yet." : "The image can't be read.");
	form_alert(1, s);
	return 0;
}

static void choose(void)
{
	static char path[300], name[64];
	char s[200];
	long now = __x86_trap14(X_CDIMAGE, 0L, 0L);
	short ok, b;
	if (now & 256) {
		sprintf(s, "[2][There is an image|in CD drive %c.][Another|Take out|Cancel]", (char)('A' + (now & 255)));
		b = form_alert(1, s);
		if (b == 2) {
			__x86_trap14(X_CDIMAGE, 2L, 0L);
			tell((int)(now & 255));
		}
		if (b != 1)
			return;
	}
	if (!path[0]) {                         /* the next time where it was the last time */
		path[0] = (char)('A' + Dgetdrv());
		path[1] = ':';
		Dgetpath(path + 2, 0);
		strcat(path, "\\*.*");
	}
	if (fsel_exinput(path, name, &ok, "Image for the CD drive:") && ok && name[0]) {
		char full[300], *p;
		int d;
		strcpy(full, path);
		p = strrchr(full, '\\');
		strcpy(p ? p + 1 : full, name);
		if ((d = put(full)) > 0) {
			sprintf(s, "[1][The image is now the disc|in drive %c.][ OK ]", (char)('A' + d));
			form_alert(1, s);
		}
	}
}

int main(int argc, char **argv)
{
	short id = appl_init(), m[8];
	if (id < 0)
		return 1;
#ifdef ACC
	(void)argc; (void)argv;
	menu_register(id, "  CD Image");
	for (;;) {
		evnt_mesag(m);
		if (m[0] == AC_OPEN)
			choose();
	}
#else
	(void)m;
	graf_mouse(ARROW, 0);
	if (argc > 1) {
		int ok = put(argv[1]) > 0;
		appl_exit();
		return !ok;
	}
	choose();
	appl_exit();
	return 0;
#endif
}
