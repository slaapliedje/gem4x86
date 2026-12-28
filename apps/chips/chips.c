/* CHIPS.PRG: which network chips this computer has, in alerts, from C:\HWINFO.TXT (boot word
 * "report"), which it can copy to a USB stick. */
#include <gem.h>
#include <osbind.h>
#include <stdio.h>
#include <string.h>

#define REPORT "C:\\HWINFO.TXT"

static char text[24576], b[8192];

static int say(const char *lines, const char *buttons, int icon)
{
	char a[400];
	snprintf(a, sizeof a, "[%d][%s][%s]", icon, lines, buttons);
	return form_alert(1, a);
}

static void copy(void)
{
	long map = Drvmap(), in, out, n;
	char to[] = "E:\\HWINFO.TXT", l[200];
	int d;
	for (d = 25; d > 3 && !(map & 1L << d); d--)    /* the last one: a stick comes after the disks */
		;
	if (d <= 3) {
		say("No USB stick here. One has to be|in when the computer starts:|put it in and restart.", " OK ", 1);
		return;
	}
	to[0] = (char)('A' + d);
	snprintf(l, sizeof l, "Write %s?", to);
	if (say(l, "Write|Cancel", 2) != 1)
		return;
	if ((in = Fopen(REPORT, 0)) < 0)
		return;
	if ((out = Fcreate(to, 0)) < 0) {
		Fclose((int)in);
		say("That drive can't be written on.", " OK ", 3);
		return;
	}
	while ((n = Fread((int)in, sizeof b, b)) > 0)
		if (Fwrite((int)out, n, b) != n) {
			n = -1;
			break;
		}
	Fclose((int)in);
	if (Fclose((int)out) < 0 || n < 0)
		say("It could not be written:|is the stick full?", " OK ", 3);
	else
		say("Done. Wait until the stick's|light is still, then take it out.", " OK ", 1);
}

int main(void)
{
	long h, n = 0;
	int k = 0;
	char *p, *e, *q;
	appl_init();
	graf_mouse(ARROW, NULL);
	if ((h = Fopen(REPORT, 0)) >= 0) {
		n = Fread((int)h, sizeof text - 1, text);
		Fclose((int)h);
	}
	text[n > 0 ? n : 0] = 0;
	if ((p = strstr(text, "== network ==")) == NULL) {
		say("No C:\\HWINFO.TXT with the network|chips in it. TOS writes it when it|starts with the word \"report\".", " OK ", 3);
		appl_exit();
		return 1;
	}
	for (p = strchr(p, '\n') + 1; (e = strpbrk(p, "\r\n")) != NULL && e > p; p = strchr(e, '\n') + 1) {
		char l[300], end = *e;
		*e = 0;
		k++;
		/* "10DE:0AB0 rev B1 sub 10DE:CB79 wired, Nvidia nForce, MCP79" */
		if (strlen(p) > 34 && p[4] == ':' && (q = strchr(p + 31, ',')) != NULL) {
			*q = 0;
			snprintf(l, sizeof l, "Network chip %d: %s|%s|chip  %.9s, revision %.2s|board %.9s", k, p + 31, q + 2, p, p + 14, p + 21);
			*q = ',';
		} else
			snprintf(l, sizeof l, "%.60s", p);
		*e = end;
		say(l, " Next ", 1);
		if (strchr(e, '\n') == NULL)
			break;
	}
	{       /* what TOS said about the network when it started */
		char l[300] = "TOS and the network:";
		int lines = 1;
		for (p = text; lines < 5 && (p = strstr(p, "\nnet: ")) != NULL; ) {
			int len = (int)strcspn(p += 6, "\r\n");
			while (len > 0 && lines < 5) {
				int part = len > 38 ? 38 : len;
				sprintf(l + strlen(l), "|%.*s", part, p);
				p += part;
				len -= part;
				lines++;
			}
		}
		if (lines > 1)
			say(l, " Next ", 1);
	}
	if (say("All about this computer is in|C:\\HWINFO.TXT. Copy it to a|USB stick?", "Copy| No ", 2) == 1)
		copy();
	appl_exit();
	return 0;
}
