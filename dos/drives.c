/* Drives of the DOS side, see drives.h. */
#define DRIVES_C
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "drives.h"

static struct { char root[200], cwd[130]; int there; } map[26]; /* root: no \ at the end; cwd: "" or "\GAMES\X" */
static int cur = -1;                    /* DOS's current drive; GEMDOS's own is only that when it stands for nothing */

static int letter(const char *p) { return p[0] && p[1] == ':' ? (p[0] & 0xDF) - 'A' : -1; }
static int now(void) { return cur < 0 ? (cur = Dgetdrv()) : cur; }

int drv_map(int d, const char *folder)
{
	size_t l = strlen(folder);
	if (d < 0 || d > 25 || l >= sizeof map[0].root) return 0;
	(void)now();
	strcpy(map[d].root, folder);
	while (l && map[d].root[l - 1] == '\\') map[d].root[--l] = 0;
	map[d].cwd[0] = 0;
	map[d].there = 1;
	return 1;
}

int drv_dos(int d)
{
	for (int i = 0; i < 26; i++)
		if (map[i].there && map[i].root[0] && !map[i].root[2] && letter(map[i].root) == d) return i;
	return d;
}

/* cwd and p put together, without . and ..: "\A\B", or "" */
static void walk(char *o, size_t size, const char *cwd, const char *p)
{
	size_t n = 0;
	if (*p != '\\') { strcpy(o, cwd); n = strlen(o); }
	while (*p) {
		size_t l;
		while (*p == '\\') p++;
		l = strcspn(p, "\\");
		if (l == 2 && p[0] == '.' && p[1] == '.') { while (n && o[n - 1] != '\\') n--; if (n) n--; }
		else if (l && !(l == 1 && *p == '.') && n + l + 2 < size) { o[n++] = '\\'; memcpy(o + n, p, l); n += l; }
		p += l;
	}
	o[n] = 0;
}

const char *drv_real(const char *p)
{
	static char b[2][340];
	static int w;
	char *o = b[w ^= 1], in[136];
	int d = letter(p);
	const char *r = d < 0 ? p : p + 2;
	if (d < 0) d = now();
	if (d < 0 || d > 25 || !map[d].there) return p;
	walk(in, sizeof in, map[d].cwd, r);
	snprintf(o, sizeof b[0], "%s%s", map[d].root, in[0] ? in : *r ? "\\" : "");
	return o;
}

long drv_setdrv(int d)
{
	(void)now();
	cur = d;
	if (d >= 0 && d < 26 && !map[d].there) (void)Dsetdrv((short)d);
	return drv_drives();
}

int drv_getdrv(void) { return now(); }

long drv_drives(void)
{
	long m = Drvmap();
	for (int i = 0; i < 26; i++) if (map[i].there) m |= 1L << i;
	return m;
}

int drv_free(int d)
{
	int i = d ? d - 1 : now();
	return i >= 0 && i < 26 && map[i].there ? letter(map[i].root) + 1 : d;
}

long drv_getpath(char *b, int d)
{
	int i = d ? d - 1 : now();
	if (i < 0 || i > 25 || !map[i].there) return Dgetpath(b, (short)d);
	strcpy(b, map[i].cwd);
	return 0;
}

long drv_setpath(const char *p)
{
	int d = letter(p), i = d < 0 ? now() : d;
	char in[136], full[340];
	if (i < 0 || i > 25) return -34;
	if (!map[i].there) return Dsetpath(p);
	walk(in, sizeof in, map[i].cwd, d < 0 ? p : p + 2);
	if (in[0]) {
		long a;
		snprintf(full, sizeof full, "%s%s", map[i].root, in);
		a = Fattrib(full, 0, 0);
		if (a < 0 || !(a & 16) || strlen(in) >= sizeof map[0].cwd) return -34;
	}
	for (char *q = in; *q; q++) if (*q >= 'a' && *q <= 'z') *q = (char)(*q - 32);
	strcpy(map[i].cwd, in);
	return 0;
}
