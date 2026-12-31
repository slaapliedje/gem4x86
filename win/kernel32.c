/* KERNEL32: files, memory, time and what a C library asks at its start. Text is ANSI (code page 1252): programs are told
 * that this is Windows 98, and use the functions ending in A. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <osbind.h>
#include <mintbind.h>
#include <mint/basepage.h>
#include <mint/ssystem.h>
#include "win.h"

/* ---- handles -------------------------------------------------------------------------------- */

#define NH 2048
static struct handle hs[NH];
HANDLE handle_new(int kind, int fd, void *p)
{
	for (u32 i = 1; i < NH; i++)
		if (!hs[i].kind) {
			hs[i] = (struct handle){ kind, fd, p, 0, 0 };
			return i * 4;
		}
	fail(4);
	return 0;
}
struct handle *handle_get(HANDLE h, int kind)
{
	if (h & 3 || h / 4 >= NH || !hs[h / 4].kind || (kind && hs[h / 4].kind != kind)) {
		fail(6);
		return NULL;
	}
	return &hs[h / 4];
}

/* GEMDOS's errors as Windows's */
static u32 bad(long r)
{
	switch (r) {
	case -33: return fail(2);
	case -34: return fail(3);
	case -35: return fail(4);
	case -36: return fail(5);
	case -37: return fail(6);
	case -39: return fail(8);
	case -46: return fail(15);
	case -49: return fail(18);
	case -13: return fail(19);
	case -2:  return fail(21);
	}
	return fail(31);
}

/* ---- names ---------------------------------------------------------------------------------- */

/* Any name as a full one with backslashes: C:\DIR\FILE, without . and .. */
static void full_name(const char *n, char *to)
{
	char s[520];
	int d = Dgetdrv(), k = 0;
	if (n[0] && n[1] == ':') {
		d = toupper((u8)n[0]) - 'A';
		n += 2;
	}
	if (*n == '\\' || *n == '/')
		strncpy(s, n, sizeof s - 1);
	else {
		char dir[260];
		if (Dgetpath(dir, (short)(d + 1)) < 0)
			dir[0] = 0;
		snprintf(s, sizeof s, "%s\\%s", dir, n);
	}
	s[sizeof s - 1] = 0;
	to[k++] = (char)('A' + d);
	to[k++] = ':';
	for (char *p = s; *p;) {
		while (*p == '\\' || *p == '/')
			p++;
		char *e = p;
		while (*e && *e != '\\' && *e != '/')
			e++;
		int len = (int)(e - p);
		if (len == 2 && p[0] == '.' && p[1] == '.') {
			while (k > 2 && to[--k] != '\\')
				;
		} else if (len && !(len == 1 && *p == '.') && k + len < 256) {
			to[k++] = '\\';
			memcpy(to + k, p, (size_t)len);
			k += len;
		}
		p = e;
	}
	if (k == 2)
		to[k++] = '\\';
	to[k] = 0;
}
#define FULL(n) char full[264]; full_name(n, full)

static u32 give(char *to, u32 room, const char *s)      /* a string, as many functions give one */
{
	u32 n = (u32)strlen(s);
	if (n >= room)
		return n + 1;
	strcpy(to, s);
	return n;
}

W static u32 GetFullPathNameA(const char *n, u32 room, char *to, char **file)
{
	FULL(n);
	u32 r = give(to, room, full);
	if (file && r < room) {
		char *b = strrchr(to, '\\');
		*file = b && b[1] ? b + 1 : NULL;
	}
	return r;
}
W static u32 GetCurrentDirectoryA(u32 room, char *to)
{
	FULL(".");
	return give(to, room, full);
}
W static u32 SetCurrentDirectoryA(const char *n)
{
	FULL(n);
	(void)Dsetdrv(full[0] - 'A');
	long r = Dsetpath(full + 2);
	return r < 0 ? bad(r) : 1;
}
W static u32 GetWindowsDirectoryA(char *to, u32 room) { return give(to, room, "C:\\WINDOWS"); }
W static u32 GetSystemDirectoryA(char *to, u32 room) { return give(to, room, sees_nt((u32)__builtin_return_address(0)) ? "C:\\WINDOWS\\SYSTEM32" : "C:\\WINDOWS\\SYSTEM"); }
char roomy_drive(void)                          /* the drive with the most room */
{
	static char where;
	u32 best = 0;
	if (where) return where;
	where = 'C';
	for (int d = 2; d < 26; d++) {
		_DISKINFO i;
		if (!((u32)Drvmap() >> d & 1) || Dfree(&i, (short)(d + 1)) < 0) continue;
		u32 mb = (u32)(((u64)(u32)i.b_free * (u32)i.b_secsiz * (u32)i.b_clsiz) >> 20);
		if (mb > best) best = mb, where = (char)('A' + d);
	}
	return where;
}
W static u32 GetDiskFreeSpaceExA(const char *n, u64 *mine, u64 *all, u64 *fr)
{
	_DISKINFO i;
	long r = Dfree(&i, n && n[0] && n[1] == ':' ? (short)(toupper((u8)n[0]) - 'A' + 1) : 0);
	if (r < 0) return bad(r);
	u64 c = (u64)(u32)i.b_secsiz * (u32)i.b_clsiz;
	if (mine) *mine = c * (u32)i.b_free;
	if (fr) *fr = c * (u32)i.b_free;
	if (all) *all = c * (u32)i.b_total;
	return 1;
}
/* \TEMP on the drive with the most room: an installer may unpack a whole game there */
W static u32 GetTempPathA(u32 room, char *to)
{
	static char where[12];
	if (!where[0]) {
		strcpy(where, "C:\\");
		where[0] = roomy_drive();
		strcpy(where + 3, "TEMP");
		long r = Dcreate(where);
		strcpy(where + (r < 0 && Fattrib(where, 0, 0) < 0 ? 3 : 7), r < 0 && Fattrib(where, 0, 0) < 0 ? "" : "\\");
	}
	return give(to, room, where);
}
W static u32 GetLogicalDriveStringsA(u32 room, char *to)
{
	u32 m = (u32)Drvmap() & 0x3FFFFFF, n = 0;
	for (int i = 0; i < 26; i++) n += (m >> i & 1) * 4;
	if (n >= room) return n + 1;
	for (int i = 0; i < 26; i++)
		if (m >> i & 1) *to++ = (char)('A' + i), *to++ = ':', *to++ = '\\', *to++ = 0;
	*to = 0;
	return n;
}
W static u32 GetLogicalDrives(void) { return (u32)Drvmap(); }
W static u32 GetDriveTypeA(const char *n)
{
	char c = n && n[0] ? n[0] : (char)('A' + Dgetdrv());
	int d = toupper((u8)c) - 'A';
	if (d < 0 || d > 25 || !((u32)Drvmap() >> d & 1))
		return 1;
	if (d < 2)
		return 2;
	return (trap_14_wll(0x560D, 0L, 0L) & 255) == d ? 5 : 3;        /* X_CDIMAGE 0: which drive is the CD's */
}
W static u32 GetDiskFreeSpaceA(const char *n, u32 *spc, u32 *bps, u32 *fr, u32 *all)
{
	long i[4];
	long r = Dfree(i, n && n[1] == ':' ? (short)(toupper((u8)n[0]) - 'A' + 1) : 0);
	if (r < 0)
		return bad(r);
	u32 k = 1;                              /* never more than 2 GB, as on Windows 98 */
	while ((u64)(u32)i[1] * (u32)i[2] * (u32)i[3] / k > 0x7FFF0000u)
		k *= 2;
	*spc = (u32)i[3];
	*bps = (u32)i[2];
	*fr = (u32)i[0] / k;
	*all = (u32)i[1] / k;
	return 1;
}
W static u32 GetFileAttributesA(const char *n)
{
	FULL(n);
	if (!full[3])
		return (u32)Drvmap() >> (full[0] - 'A') & 1 ? 0x10 : INVALID;
	long r = Fattrib(full, 0, 0);
	if (r < 0) {
		bad(r);
		return INVALID;
	}
	r &= 0x37;
	return r ? (u32)r : 0x80;
}
W static u32 SetFileAttributesA(const char *n, u32 a)
{
	FULL(n);
	long r = Fattrib(full, 1, (short)(a & 0x27));
	return r < 0 ? bad(r) : 1;
}
W static u32 CreateDirectoryA(const char *n, void *sec)
{
	(void)sec;
	FULL(n);
	if (GetFileAttributesA(n) != INVALID)
		return fail(183);
	long r = Dcreate(full);
	return r < 0 ? bad(r) : 1;
}
W static u32 RemoveDirectoryA(const char *n) { FULL(n); long r = Ddelete(full); return r < 0 ? bad(r) : 1; }
W static u32 DeleteFileA(const char *n) { FULL(n); long r = Fdelete(full); return r < 0 ? bad(r) : 1; }
W static u32 MoveFileA(const char *a, const char *b)
{
	FULL(a);
	char to[264];
	full_name(b, to);
	long r = Frename(0, full, to);
	return r < 0 ? bad(r) : 1;
}

/* ---- time ----------------------------------------------------------------------------------- */

struct systime { u16 y, m, wd, d, h, min, s, ms; };
static long days(int y, int m, int d)           /* since 1 January 1601 */
{
	if (m < 3)
		y--, m += 12;
	return 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 1 + 306 - 584754 - 1 + 365 + 24;
}
static u64 to_ft(const struct systime *t)
{
	static long base;
	if (!base)
		base = days(1601, 1, 1);
	u64 s = (u64)(days(t->y, t->m, t->d) - base) * 86400 + t->h * 3600u + t->min * 60u + t->s;
	return (s * 1000 + t->ms) * 10000;
}
static void from_ft(u64 f, struct systime *t)
{
	u64 ms = f / 10000;
	long n = (long)(ms / 86400000), y;
	u32 r = (u32)(ms % 86400000);
	t->wd = (u16)((n + 1) % 7);
	for (y = 1601; ; y++) {
		long len = (y % 4 == 0 && y % 100) || y % 400 == 0 ? 366 : 365;
		if (n < len)
			break;
		n -= len;
	}
	int leap = (y % 4 == 0 && y % 100) || y % 400 == 0, m = 0;
	static const u8 ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	for (; n >= ml[m] + (m == 1 && leap); m++)
		n -= ml[m] + (m == 1 && leap);
	*t = (struct systime){ (u16)y, (u16)(m + 1), t->wd, (u16)(n + 1), (u16)(r / 3600000), (u16)(r / 60000 % 60), (u16)(r / 1000 % 60), (u16)(r % 1000) };
}
static u64 dos_ft(u32 date, u32 time)
{
	struct systime t = { (u16)(1980 + (date >> 9)), (u16)(date >> 5 & 15), 0, (u16)(date & 31), (u16)(time >> 11), (u16)(time >> 5 & 63), (u16)((time & 31) * 2), 0 };
	if (!t.m) t.m = 1;
	if (!t.d) t.d = 1;
	return to_ft(&t);
}
W static void GetLocalTime(struct systime *t) { from_ft(dos_ft(Tgetdate(), Tgettime()), t); }
W static u32 SetLocalTime(const struct systime *t) { (void)t; return fail(5); }
W static u32 GetTimeZoneInformation(u32 *z) { memset(z, 0, 172); return 0; }      /* the local time is all there is */
W static u32 FileTimeToSystemTime(const u64 *f, struct systime *t) { from_ft(*f, t); return 1; }
W static u32 SystemTimeToFileTime(const struct systime *t, u64 *f) { *f = to_ft(t); return 1; }
W static u32 same_time(const u64 *a, u64 *b) { *b = *a; return 1; }
W static u32 GetTickCount(void) { return ticks(); }
static u64 tsc(void) { u32 a, d; __asm__ volatile("rdtsc" : "=a"(a), "=d"(d)); return (u64)d << 32 | a; }
W static u32 QueryPerformanceFrequency(u64 *f) { *f = 1000; return 1; }
W static u32 QueryPerformanceCounter(u64 *c) { (void)tsc; *c = ticks(); return 1; }
W static void Sleep(u32 ms)
{
	u32 t0 = ticks();
	if (!ms) { (void)Syield(); strands_turn(); return; }
	if (nthreads == 1 && ms < 65536) { (void)Fselect((u16)ms, 0L, 0L, 0L); return; }
	do {
		u32 left = ms == INVALID ? 1000 : ms - (ticks() - t0);
		relax(left > 10 ? 10 : left);
	} while (ms == INVALID || ticks() - t0 < ms);
	busy();
}

/* ---- files ---------------------------------------------------------------------------------- */

W static HANDLE CreateFileA(const char *n, u32 access, u32 share, void *sec, u32 how, u32 attr, HANDLE like)
{
	(void)share, (void)sec, (void)attr, (void)like;
	if (!strncmp(n, "\\\\.\\", 4)) {              /* a device */
		void *d;
		if (n[4] && n[5] == ':' && !n[6]) {
			d = cd_open(toupper((u8)n[4]) - 'A');
			if (!d) note("win: no device %s", n);
			return d ? handle_new(H_RAWCD, 0, d) : (fail(5), INVALID);
		}
		d = driver_open(n + 4);
		if (!d) note("win: no device %s", n);
		return d ? handle_new(H_DEVICE, 0, d) : (fail(2), INVALID);
	}
	FULL(n);
	int there = GetFileAttributesA(n) != INVALID;
	short mode = access >> 30 == 3 ? 2 : access & 0x40000000 ? 1 : 0;
	long fd;
	if (how == 1 && there) {
		fail(80);
		return INVALID;
	}
	if (there && GetFileAttributesA(n) & 16) {      /* a folder can't be opened like this: programs ask in this way whether it is there */
		fail(5);
		return INVALID;
	}
	if ((how == 3 || how == 5) && !there) {
		fail(2);
		return INVALID;
	}
	if (how == 2 || how == 5 || !there) {   /* CREATE_ALWAYS, TRUNCATE_EXISTING, or a new one */
		fd = Fcreate(full, 0);
	} else
		fd = Fopen(full, mode);
	if (fd < 0) {
		bad(fd);
		return INVALID;
	}
	teb->error = there && (how == 2 || how == 4) ? 183 : 0;
	HANDLE h = handle_new(H_FILE, (int)fd, NULL);
	return h ? h : INVALID;
}
struct search { long dir; char pat[260]; char path[264]; };       /* FindFirstFile's */
void mapping_close(void *p);                    /* version.c */
W static u32 CloseHandle(HANDLE h)
{
	struct handle *p = handle_get(h, 0);
	if (!p)
		return 0;
	if (p->kind == H_FILE && p->fd > 2)
		(void)Fclose((short)p->fd);
	if (p->kind == H_FIND) {
		(void)Dclosedir(((struct search *)p->p)->dir);
		free(p->p);
	}
	if (p->kind == H_DEVICE)
		driver_close(p->p);
	if (p->kind == H_RAWCD)
		free(p->p);
	if (p->kind == H_MAPPING)
		mapping_close(p->p);
	p->kind = H_FREE;
	return 1;
}
W static u32 ReadFile(HANDLE h, void *to, u32 n, u32 *got, void *over)
{
	(void)over;
	struct handle *p = handle_get(h, 0);
	if (p && p->kind == H_RAWCD)
		return cd_readfile(p->p, to, n, got);
	p = handle_get(h, H_FILE);
	if (!p)
		return 0;
	long r = Fread((short)p->fd, (long)n, to);
	if (got)
		*got = r < 0 ? 0 : (u32)r;
	return r < 0 ? bad(r) : 1;
}
W static u32 WriteFile(HANDLE h, const void *from, u32 n, u32 *put, void *over)
{
	(void)over;
	struct handle *p = handle_get(h, H_FILE);
	if (!p)
		return 0;
	long r;
	if (p->fd == 1 || p->fd == 2) {         /* the console wants CR before LF */
		const char *s = from;
		for (u32 i = 0; i < n; i++) {
			if (s[i] == '\n' && (!i || s[i - 1] != '\r'))
				(void)Fwrite(1, 1L, "\r");
			(void)Fwrite(1, 1L, s + i);
		}
		r = (long)n;
	} else
		r = Fwrite((short)p->fd, (long)n, from);
	if (put)
		*put = r < 0 ? 0 : (u32)r;
	return r < 0 ? bad(r) : (u32)r < n ? fail(112) : 1;
}
W static u32 SetFilePointer(HANDLE h, s32 lo, s32 *hi, u32 how)
{
	struct handle *p = handle_get(h, 0);
	if (p && p->kind == H_RAWCD)
		return cd_seek(p->p, (u32)lo);
	p = handle_get(h, H_FILE);
	if (!p)
		return INVALID;
	long at = lo, end, now = Fseek(0L, (short)p->fd, 1);
	if (how) {                              /* past the end is allowed: the next write fills up */
		end = how == 2 ? Fseek(0L, (short)p->fd, 2) : now;
		at += end;
	}
	if (at < 0 || now < 0) {
		fail(131);
		return INVALID;
	}
	long r = Fseek(at, (short)p->fd, 0);
	if (hi)
		*hi = 0;
	if (r < 0) {
		bad(r);
		return INVALID;
	}
	teb->error = 0;
	return (u32)r;
}
W static u32 GetFileSize(HANDLE h, u32 *hi)
{
	struct handle *p = handle_get(h, H_FILE);
	if (!p)
		return INVALID;
	long now = Fseek(0L, (short)p->fd, 1), n = Fseek(0L, (short)p->fd, 2);
	(void)Fseek(now, (short)p->fd, 0);
	if (hi)
		*hi = 0;
	teb->error = 0;
	return (u32)n;
}
W static u32 GetFileType(HANDLE h)
{
	struct handle *p = handle_get(h, H_FILE);
	return !p ? 0 : p->fd < 3 ? 2 : 1;
}
W static u32 SetFileTime(HANDLE h, const u64 *c, const u64 *a, const u64 *w)
{
	(void)c, (void)a;
	struct handle *p = handle_get(h, H_FILE);
	if (!p || !w)
		return p != NULL;
	struct systime t;
	from_ft(*w, &t);
	_DOSTIME d = { (u16)(t.h << 11 | t.min << 5 | t.s / 2), (u16)((t.y - 1980) << 9 | t.m << 5 | t.d) };
	(void)Fdatime(&d, (short)p->fd, 1);
	return 1;
}
W static u32 GetFileTime(HANDLE h, u64 *c, u64 *a, u64 *w)
{
	struct handle *p = handle_get(h, H_FILE);
	_DOSTIME d;
	if (!p || Fdatime(&d, (short)p->fd, 0) < 0) return 0;
	const u16 *q = (const u16 *)&d;                 /* time, date */
	u64 t = dos_ft(q[1], q[0]);
	if (c) *c = t;
	if (a) *a = t;
	if (w) *w = t;
	return 1;
}
W static u32 GetFileInformationByHandle(HANDLE h, u32 *i)
{
	struct handle *p = handle_get(h, H_FILE);
	if (!p)
		return 0;
	_DOSTIME d = { 0, 0 };
	(void)Fdatime(&d, (short)p->fd, 0);
	u64 t = dos_ft(d.date, d.time);
	memset(i, 0, 52);
	i[0] = 0x80;
	for (int k = 1; k < 7; k += 2)
		memcpy(i + k, &t, 8);
	i[9] = GetFileSize(h, NULL);
	i[10] = 1;
	return 1;
}
W static u32 yes1(u32 a) { (void)a; return 1; }
W static u32 yes5(u32 a, u32 b, u32 c, u32 d, u32 e) { (void)a, (void)b, (void)c, (void)d, (void)e; return 1; }

W static u32 CopyFileA(const char *a, const char *b, u32 noover)
{
	FULL(a);
	char to[264];
	static char buf[32768] __attribute__((aligned(16)));
	full_name(b, to);
	if (noover && GetFileAttributesA(b) != INVALID)
		return fail(80);
	long in = Fopen(full, 0), out, n = 0;
	if (in < 0)
		return bad(in);
	if ((out = Fcreate(to, 0)) < 0) {
		(void)Fclose((short)in);
		return bad(out);
	}
	while ((n = Fread((short)in, (long)sizeof buf, buf)) > 0)
		if (Fwrite((short)out, n, buf) != n) {
			n = -36;
			fail(112);
			break;
		}
	_DOSTIME d;
	(void)Fdatime(&d, (short)in, 0);
	(void)Fdatime(&d, (short)out, 1);
	(void)Fclose((short)in);
	(void)Fclose((short)out);
	return n >= 0;
}

/* WIN32_FIND_DATAA */
struct found { u32 attr; u32 ct[2], at[2], wt[2]; u32 hi, lo, r0, r1; char name[260], alt[14]; };

static int match(const char *p, const char *n)  /* * and ?, upper or lower case */
{
	for (; *p; p++, n++) {
		if (*p == '*') {
			while (*p == '*')
				p++;
			for (;; n++) {
				if (match(p, n))
					return 1;
				if (!*n)
					return 0;
			}
		}
		if (!*n || (*p != '?' && toupper((u8)*p) != toupper((u8)*n)))
			return 0;
	}
	return !*n;
}

static int found_next(struct search *s, struct found *f)
{
	char b[300];
	u16 x[26];
	long xr, r;
	while ((r = Dxreaddir((int)sizeof b, s->dir, b, (void *)x, &xr)) == 0) {
		if (!match(s->pat, b + 4))
			continue;
		memset(f, 0, sizeof *f);
		u64 t = dos_ft(x[15], x[14]);
		f->attr = x[20] & 0x37 ? x[20] & 0x37 : 0x80;
		memcpy(f->ct, &t, 8), memcpy(f->at, &t, 8), memcpy(f->wt, &t, 8);
		f->lo = *(u32 *)(void *)(x + 8);
		strncpy(f->name, b + 4, sizeof f->name - 1);
		return 1;
	}
	return (int)bad(r);
}
W static HANDLE FindFirstFileA(const char *n, struct found *f)
{
	struct search *s = calloc(1, sizeof *s);
	HANDLE h;
	if (!s)
		return INVALID;
	full_name(n, s->path);
	char *b = strrchr(s->path, '\\');
	strcpy(s->pat, b + 1);
	if (!strcmp(s->pat, "*.*"))             /* that is all files, with a dot or without */
		strcpy(s->pat, "*");
	b[b == s->path + 2] = 0;
	s->dir = Dopendir(s->path, 0);
	if (s->dir < 0 || !found_next(s, f)) {
		if (s->dir < 0)
			bad(s->dir);
		else {
			(void)Dclosedir(s->dir);
			fail(2);
		}
		free(s);
		return INVALID;
	}
	if (!(h = handle_new(H_FIND, 0, s))) {
		(void)Dclosedir(s->dir);
		free(s);
		return INVALID;
	}
	return h;
}
W static u32 FindNextFileA(HANDLE h, struct found *f)
{
	struct handle *p = handle_get(h, H_FIND);
	return p ? (u32)found_next(p->p, f) : 0;
}

/* ---- memory --------------------------------------------------------------------------------- */

W static void *HeapAlloc(HANDLE h, u32 flags, u32 n)
{
	(void)h;
	u32 *p = malloc(n + 16);
	if (!p)
		return (void *)fail(8);
	p[0] = n;
	p[1] = 0x48454150;
	if (flags & 8)
		memset(p + 4, 0, n);
	return p + 4;
}
W static u32 HeapFree(HANDLE h, u32 flags, void *q)
{
	(void)h, (void)flags;
	u32 *p = (u32 *)q - 4;
	if (!q)
		return 1;
	if (p[1] != 0x48454150)
		return fail(87);
	p[1] = 0;
	free(p);
	return 1;
}
W static u32 HeapSize(HANDLE h, u32 flags, const void *q) { (void)h, (void)flags; return ((const u32 *)q)[-4]; }
W static void *HeapReAlloc(HANDLE h, u32 flags, void *q, u32 n)
{
	void *p;
	if (flags & 16)                         /* where it is, or not at all */
		return n <= HeapSize(h, 0, q) ? q : (void *)fail(8);
	if (!(p = HeapAlloc(h, flags, n)))
		return NULL;
	u32 old = HeapSize(h, 0, q);
	memcpy(p, q, old < n ? old : n);
	HeapFree(h, 0, q);
	return p;
}
W static HANDLE HeapCreate(u32 f, u32 a, u32 b) { (void)f, (void)a, (void)b; return 0x10000; }
W static HANDLE GetProcessHeap(void) { return 0x10000; }
W static u32 HeapValidate(HANDLE h, u32 f, const void *p) { (void)h, (void)f, (void)p; return 1; }
W static u32 HeapCompact(HANDLE h, u32 f) { (void)h, (void)f; return 0x100000; }
W static void *GlobalAlloc(u32 flags, u32 n) { return HeapAlloc(0, flags & 0x40 ? 8 : 0, n); }
W static void *GlobalFree(void *p) { HeapFree(0, 0, p); return NULL; }

/* Memory by VirtualAlloc: in units of 64 KB, from chunks that GEMDOS gives in larger pieces. What is reserved is there. */
#define UNIT 65536u
static struct chunk { u32 at, n; u8 *map; } chunks[64]; /* map: a byte for each unit: 0 free, 1 a block begins, 2 it goes on */
static struct chunk *chunk_of(u32 at)
{
	for (int i = 0; i < 64; i++)
		if (chunks[i].n && at - chunks[i].at < chunks[i].n * UNIT) return &chunks[i];
	return NULL;
}
static u32 units(struct chunk *c, u32 n)                /* n in a row that are free, taken */
{
	for (u32 i = 0, run = 0; i < c->n; i++) {
		run = c->map[i] ? 0 : run + 1;
		if (run == n) {
			i -= n - 1;
			memset(c->map + i, 2, n);
			c->map[i] = 1;
			memset((void *)(c->at + i * UNIT), 0, n * UNIT);
			return c->at + i * UNIT;
		}
	}
	return 0;
}
W static u32 VirtualAlloc(u32 at, u32 n, u32 how, u32 prot)
{
	(void)prot;
	u32 q, k = (n + UNIT - 1) / UNIT;
	if (at) {                                       /* part of one that is reserved: it is all there */
		struct chunk *c = chunk_of(at);
		if (c && c->map[(at - c->at) / UNIT]) return at & ~4095u;
		if (!(how & 0x2000)) return fail(487);
	}
	if (!k) return fail(87);
	for (int i = 0; i < 64; i++)
		if (chunks[i].n && (q = units(&chunks[i], k)) != 0) return q;
	for (int i = 0; i < 64; i++)
		if (!chunks[i].n) {
			static u32 size = 64;                   /* 4 MB, then larger ones */
			u32 want = k > size ? k : size;
			long p = Mxalloc((long)((want + 1) * UNIT), 3);
			if (p <= 0) p = Mxalloc((long)(((want = k) + 1) * UNIT), 3);
			if (p <= 0) break;
			if (!(chunks[i].map = calloc(1, want))) { (void)Mfree(p); break; }
			chunks[i].at = ((u32)p + UNIT - 1) & ~(UNIT - 1);
			chunks[i].n = want;
			if (size < 256) size *= 2;
			return units(&chunks[i], k);
		}
	return fail(8);
}
W static u32 VirtualFree(u32 at, u32 n, u32 how)
{
	struct chunk *c = chunk_of(at);
	if (!c) return fail(487);
	u32 i = (at - c->at) / UNIT;
	if (how & 0x4000) {                             /* decommitted: empty when it is wanted again */
		if (c->map[i] && n && at + n <= c->at + c->n * UNIT) memset((void *)(at & ~4095u), 0, ((at & 4095) + n + 4095) & ~4095u);
		return 1;
	}
	if (c->map[i] != 1) return fail(487);
	do c->map[i++] = 0; while (i < c->n && c->map[i] == 2);
	return 1;
}
W static void GlobalMemoryStatus(u32 *m)
{
	/* Half of what is free, and no more than a good PC of 1998 had: games take a share of what they hear of for their
	 * caches, some nearly all (Myth II), and ask for more later, which Windows then found on the disk. */
	u32 fr = (u32)Mxalloc(-1L, 3) / 2;
	if (fr > 128u << 20)
		fr = 128u << 20;
	m[1] = 25;
	m[2] = 64u << 20;
	if (fr > m[2])
		m[2] = fr;
	m[3] = m[5] = m[7] = fr;
	m[4] = m[6] = m[2];
}
W static u32 IsBadReadPtr(u32 p, u32 n) { (void)n; return p < 0x10000; }
W static u32 VirtualQuery(u32 at, u32 *m, u32 n)        /* a program's image as a whole, else the page alone */
{
	const struct module *o = module_at(at);
	if (n < 28) return 0;
	at &= ~4095u;
	m[0] = at, m[1] = o && o->base ? (u32)o->base : at, m[2] = 0x40, m[3] = o && o->base ? (u32)o->base + o->size - at : 4096;
	m[4] = at < 0x10000 ? 0x10000 : 0x1000, m[5] = at < 0x10000 ? 1 : 0x40, m[6] = o ? 0x1000000 : 0x20000;
	return 28;
}
W static HANDLE OpenSemaphoreA(u32 how, u32 inherit, const char *name) { (void)how, (void)inherit, (void)name; return fail(2); }        /* there is none of that name */
W static void DebugBreak(void) { note("win: DebugBreak"); }

/* ---- the program and its surroundings -------------------------------------------------------- */

W static u32 GetLastError(void) { return teb->error; }
W static void SetLastError(u32 e) { teb->error = e; }
W static u32 GetVersion(void) { return sees_nt((u32)__builtin_return_address(0)) ? 0x08930005 : 0xC0000A04; }   /* 5.0.2195 or 4.10: Windows 98 */
W static u32 GetVersionExA(u32 *v)
{
	v[1] = 4, v[2] = 10, v[3] = 0x040A07CE, v[4] = 1;
	if (sees_nt((u32)__builtin_return_address(0))) v[1] = 5, v[2] = 0, v[3] = 2195, v[4] = 2;
	((char *)(v + 5))[0] = 0;
	return 1;
}
W static void GetSystemInfo(u32 *s)
{
	static const u32 i[9] = { 0, 4096, 0x400000, 0x7FFFFFFF, 1, 1, 586, 65536, 5 };
	memcpy(s, i, sizeof i);
}
W static char *GetCommandLineA(void) { return cmdline; }
W static u16 *GetCommandLineW(void)
{
	static u16 w[512];
	for (int i = 0; i < 511; i++)
		w[i] = (u8)cmdline[i];
	return w;
}
W static void GetStartupInfoA(u32 *s) { memset(s, 0, 68); s[0] = 68; }
W static HANDLE GetStdHandle(u32 n) { return n == (u32)-10 ? 4 : n == (u32)-11 ? 8 : n == (u32)-12 ? 12 : INVALID; }
W static u32 SetStdHandle(u32 n, HANDLE h) { (void)n, (void)h; return 1; }
W static u32 SetHandleCount(u32 n) { return n; }
W static u32 GetProcessWorkingSetSize(HANDLE h, u32 *lo, u32 *hi) { (void)h; *lo = 200u << 10, *hi = 1400u << 10; return 1; }
/* A child process: its handle has the number, whether it has ended (a), and its exit code (b) */
static int ended(struct handle *p)
{
	if (p->p) return strand_over(p->p, &p->b);      /* a thread of ours */
	if (!p->a) {
		long r = Pwaitpid((short)p->fd, 1, 0L);
		if (r > 0) {
			u32 code = r >> 8 & 0xFF ? (u32)(r >> 8 & 0xFF) : (u32)(r & 0x7F);
			for (int i = 0; i < NH; i++)    /* it is told once: to all handles of it */
				if ((hs[i].kind == H_PROCESS || hs[i].kind == H_THREAD) && hs[i].fd == p->fd)
					hs[i].a = 1, hs[i].b = code;
		} else if (r < 0)                       /* somebody has heard of its end already */
			p->a = 1;
	}
	return (int)p->a;
}
W static u32 GetExitCodeProcess(HANDLE h, u32 *c)
{
	struct handle *p = h == INVALID ? NULL : handle_get(h, H_PROCESS);
	if (!p && h != INVALID) return 0;
	*c = p && ended(p) ? p->b : 259;                /* STILL_ACTIVE */
	return 1;
}
static long winproc(int op, int pid, u32 its, const void *here, u32 n) { return trap_14_wllllll(X_WINPROC, (long)op, (long)pid, (long)its, (long)here, (long)n, 0L); }
static u32 paused_at(int pid) { long a = winproc(3, pid, 0, NULL, 0); return a > 0 ? (u32)a : 0; }
static int pid_of(HANDLE h, int kind)
{
	if (h == INVALID || h == INVALID - 1) return (int)teb->pid;
	struct handle *p = handle_get(h, kind);
	return p ? p->fd : -1;
}
W static u32 ReadProcessMemory(HANDLE h, u32 at, void *to, u32 n, u32 *got)
{
	long r = winproc(0, pid_of(h, H_PROCESS), at, to, n);
	if (cdlog) note("win: reads %x, %x bytes of %d: %ld (from %x)", (unsigned)at, (unsigned)n, pid_of(h, H_PROCESS), r, (unsigned)__builtin_return_address(0));
	if (got) *got = r < 0 ? 0 : n;
	return r < 0 ? fail(299) : 1;
}
W static u32 WriteProcessMemory(HANDLE h, u32 at, const void *from, u32 n, u32 *got)
{
	long r = winproc(1, pid_of(h, H_PROCESS), at, from, n);
	if (cdlog) note("win: writes %x, %x bytes of %d: %ld: %08x %08x", (unsigned)at, (unsigned)n, pid_of(h, H_PROCESS), r, n > 3 ? *(const unsigned *)from : *(const u8 *)from, n > 7 ? ((const unsigned *)from)[1] : 0);
	if (got) *got = r < 0 ? 0 : n;
	return r < 0 ? fail(998) : 1;
}
W static u32 VirtualProtect(u32 at, u32 n, u32 prot, u32 *was) { (void)at, (void)n, (void)prot; if (was) *was = 0x40; return was != NULL; }
W static u32 VirtualProtectEx(HANDLE h, u32 at, u32 n, u32 prot, u32 *was) { (void)h; return VirtualProtect(at, n, prot, was); }
W static u32 FlushInstructionCache(HANDLE h, u32 at, u32 n) { (void)h, (void)at, (void)n; __asm__ volatile("jmp 1f; 1:"); return 1; }
/* The registers of a thread that waits to be started */
static u32 regs(HANDLE h, struct context *c, int set)
{
	int pid = pid_of(h, H_THREAD);
	u32 at = pid > 0 ? paused_at(pid) : 0, f = c->flags;
	struct context t = { 0 };
	if (!at || winproc(0, pid, at + offsetof(struct paused, c), &t, sizeof t) < 0) return fail(6);
	struct context *to = set ? &t : c, *from = set ? c : &t;
	if (f & 1) to->ebp = from->ebp, to->eip = from->eip, to->cs = from->cs, to->eflags = from->eflags, to->esp = from->esp, to->ss = from->ss;
	if (f & 2) to->edi = from->edi, to->esi = from->esi, to->ebx = from->ebx, to->edx = from->edx, to->ecx = from->ecx, to->eax = from->eax;
	if (f & 4) to->gs = from->gs, to->fs = from->fs, to->es = from->es, to->ds = from->ds;
	if (f & 8) to->fp = from->fp;
	if (f & 16) memcpy(to->dr, from->dr, sizeof t.dr);
	if (set && winproc(1, pid, at + offsetof(struct paused, c), &t, sizeof t) < 0) return fail(6);
	return 1;
}
W static u32 GetThreadContext(HANDLE h, struct context *c)
{
	u32 r = regs(h, c, 0);
	if (cdlog) note("win: registers %x read: %u, eip %x eax %x", (unsigned)c->flags, (unsigned)r, (unsigned)c->eip, (unsigned)c->eax);
	return r;
}
W static u32 SetThreadContext(HANDLE h, struct context *c)
{
	if (cdlog) note("win: registers %x set: eip %x eax %x esp %x", (unsigned)c->flags, (unsigned)c->eip, (unsigned)c->eax, (unsigned)c->esp);
	return regs(h, c, 1);
}
W static u32 ResumeThread(HANDLE h)             /* how often it was paused before */
{
	struct handle *own = h < INVALID - 1 ? handle_get(h, H_THREAD) : NULL;
	if (!own || own->p) return strand_pause(h, -1);
	int pid = pid_of(h, H_THREAD);
	u32 at = pid > 0 ? paused_at(pid) : 0, one = 1, w = 0;
	if (at) (void)winproc(0, pid, at + offsetof(struct paused, waits), &w, 4);
	if (cdlog) note("win: thread of %d goes on: %u", pid, (unsigned)w);
	if (w) (void)winproc(1, pid, at, &one, 4);
	return w;
}
static const char *win_env_all(void);
W static u32 CreateProcessA(const char *app, char *line, void *sa, void *ta, u32 inherit, u32 how, char *env, const char *dir, u32 *si, u32 *pi)
{
	char prog[264], full[264], tail[130], was[264];
	const char *args = line ? line : "";
	u32 n = 0;
	(void)sa, (void)ta, (void)inherit, (void)si;
	if (app)
		snprintf(prog, sizeof prog, "%s", app);
	if (line) {                                     /* its first word is the program */
		const char *e = line, *s = line;
		while (*s == ' ') s++;
		if (*s == '"') {
			for (e = ++s; *e && *e != '"'; e++) ;
			args = *e ? e + 1 : e;
		} else {
			for (e = s; *e && *e != ' '; e++) ;
			args = e;
		}
		if (!app)
			snprintf(prog, sizeof prog, "%.*s", (int)(e - s), s);
	}
	while (*args == ' ') args++;
	if (!strchr(prog[0] ? strrchr(prog, '\\') ? strrchr(prog, '\\') : prog : "", '.'))
		strncat(prog, ".EXE", sizeof prog - strlen(prog) - 1);
	full_name(prog, full);
	if (Fattrib(full, 0, 0) < 0 && !strchr(prog, '\\')) {     /* beside this program */
		char *b = strrchr(program->path, '\\');
		snprintf(full, sizeof full, "%.*s%s", b ? (int)(b + 1 - program->path) : 0, program->path, prog);
	}
	if (Fattrib(full, 0, 0) < 0)
		return fail(2);
	/* The arguments: 125 characters fit where GEMDOS has them, more go by the environment */
	const char *e = (const char *)_base->p_env, *mine = env ? env : win_env_all();
	u32 more = 0;
	while (e && e[n]) n += (u32)strlen(e + n) + 1;
	for (const char *q = mine; *q; q += strlen(q) + 1) more += (u32)strlen(q) + 3;
	char *block = malloc(n + more + strlen(args) + 48);
	if (!block) return fail(8);
	int k = sprintf(block, "WINARGS=%s", args) + 1;
	if (how & 4) k += sprintf(block + k, "WINPAUSE=1") + 1;
	if (is_nt) k += sprintf(block + k, "WINNT=1") + 1;
	for (const char *q = mine; *q; q += strlen(q) + 1) k += sprintf(block + k, "W:%s", q) + 1;       /* its Windows environment */
	for (; n && *e; e += strlen(e) + 1)
		if (strncmp(e, "W:", 2)) k += sprintf(block + k, "%s", e) + 1;
	n = 0;
	block[k + (int)n] = 0;
	tail[0] = (char)snprintf(tail + 1, 126, "%s", strlen(args) < 126 ? args : "");
	if (dir) {
		full_name(".", was);
		(void)SetCurrentDirectoryA(dir);
	}
	long pid = Pexec(100, full, tail, block);
	if (cdlog) note("win: starts %s %s, how %x: %ld", full, args, (unsigned)how, pid);
	if (dir)
		(void)SetCurrentDirectoryA(was);
	free(block);
	if (pid < 0)
		return bad(pid);
	pi[0] = handle_new(H_PROCESS, (int)pid, NULL);
	while (how & 4 && !paused_at((int)pid)) {       /* its image is there when this returns */
		struct handle *p = handle_get(pi[0], H_PROCESS);
		if (!p || ended(p)) return fail(193);
		relax(5);
	}
	pi[1] = handle_new(H_THREAD, (int)pid, NULL);
	pi[2] = (u32)pid;
	pi[3] = (u32)pid << 8 | 1;
	return 1;
}
int run_program(const char *f, const char *args, const char *dir, u32 *process)       /* started, and on its own from then on */
{
	u32 pi[4];
	char *line = malloc(strlen(f) + (args ? strlen(args) : 0) + 4);
	if (!line) return 0;
	sprintf(line, "\"%s\" %s", f, args ? args : "");
	u32 r = CreateProcessA(NULL, line, NULL, NULL, 0, 0, NULL, dir, NULL, pi);
	free(line);
	if (r) CloseHandle(pi[1]);
	if (r && process) *process = pi[0];
	else if (r) CloseHandle(pi[0]);
	return r != 0;
}
static char *narrow(const u16 *w)               /* to be freed */
{
	u32 n = 0;
	if (!w) return NULL;
	while (w[n]) n++;
	char *s = malloc(n + 1);
	for (u32 i = 0; s && i <= n; i++) s[i] = (char)(w[i] < 256 ? w[i] : '?');
	return s;
}
W static u32 LoadLibraryA(const char *n);
W static u32 LoadLibraryW(const u16 *n) { char *s = narrow(n); u32 h = LoadLibraryA(s); free(s); return h; }
W static void OutputDebugStringW(const u16 *n) { char *s = narrow(n); note("win: \"%s\"", s); free(s); }
W u32 GlobalAddAtomA(const char *n);            /* version.c */
W static u32 GlobalAddAtomW(const u16 *n) { if ((u32)n < 65536) return (u32)n; char *s = narrow(n); u32 a = GlobalAddAtomA(s); free(s); return a; }
W static u32 CreateProcessW(const u16 *app, u16 *line, void *sa, void *ta, u32 inherit, u32 how, char *env, const u16 *dir, u32 *si, u32 *pi)
{
	char *a = narrow(app), *l = narrow(line), *d = narrow(dir);
	u32 r = CreateProcessA(a, l, sa, ta, inherit, how, how & 0x400 ? NULL : env, d, si, pi);
	free(a), free(l), free(d);
	return r;
}
W u32 WaitForInputIdle(HANDLE h, u32 ms);
W u32 WaitForInputIdle(HANDLE h, u32 ms) { (void)h, (void)ms; (void)Fselect(200, 0L, 0L, 0L); return 0; }
W static u32 SetEndOfFile(HANDLE h)
{
	struct handle *p = handle_get(h, H_FILE);
	long at, r;
	if (!p) return 0;
	at = Fseek(0, (short)p->fd, 1);
	r = at < 0 ? at : Fcntl((short)p->fd, (long)&at, 0x4604);       /* FTRUNCATE */
	return r < 0 ? bad(r) : 1;
}
W static int lstrlenA(const char *s) { return s ? (int)strlen(s) : 0; }
W static char *lstrcpyA(char *to, const char *s) { return strcpy(to, s ? s : ""); }
W static char *lstrcatA(char *to, const char *s) { return strcat(to, s ? s : ""); }
W static char *lstrcpynA(char *to, const char *s, int n) { if (n > 0) strncpy(to, s ? s : "", (size_t)n), to[n - 1] = 0; return to; }
W static int lstrcmpA(const char *a, const char *b) { return strcmp(a, b); }
W static int lstrcmpiA(const char *a, const char *b) { return strcasecmp(a, b); }
W static HANDLE GetCurrentProcess(void) { return INVALID; }
W static HANDLE GetCurrentThread(void) { return INVALID - 1; }
W static u32 GetCurrentProcessId(void) { return teb->pid; }
W static u32 GetCurrentThreadId(void) { return teb->tid; }
W static void ExitProcess(u32 code) { win_exit((int)code); }
W static u32 TerminateProcess(HANDLE h, u32 code)
{
	if (h == INVALID)
		win_exit((int)code);
	return fail(6);
}
W static u32 GetModuleFileNameA(u32 m, char *to, u32 room)
{
	struct module *p = m ? module_at(m) : program;
	if (!p)
		return fail(126);
	give(to, room, p->path);
	return (u32)strlen(to);
}
static u32 mod_handle(struct module *m) { return !m ? 0 : m->ours ? m->ours->at ? m->ours->at : (u32)m : (u32)m->base; }
static struct module *of_handle(u32 h)
{
	for (struct module *m = modules; m; m = m->next)
		if (mod_handle(m) == h)
			return m;
	fail(126);
	return NULL;
}
W static u32 GetModuleHandleA(const char *n)
{
	if (!n)
		return (u32)program->base;
	const char *b = n;
	for (const char *p = n; *p; p++)
		if (*p == '\\' || *p == '/')
			b = p + 1;
	for (struct module *m = modules; m; m = m->next) {
		const char *q = strrchr(m->path, '\\');
		q = q ? q + 1 : m->path;
		size_t l = strcspn(q, ".");
		if (!strcasecmp(q, b) || (!strchr(b, '.') && strlen(b) == l && !strncasecmp(q, b, l)))
			return mod_handle(m);
	}
	for (const struct dll *d = dlls; d->name; d++)
		if (!strcasecmp(d->name, b) || !strncasecmp(d->name, b, strlen(b)))
			return mod_handle(load_module(d->name));
	return fail(126);
}
W static u32 GetModuleHandleW(const u16 *n)
{
	char a[260];
	int i = 0;
	if (!n)
		return GetModuleHandleA(NULL);
	for (; n[i] && i < 259; i++)
		a[i] = (char)n[i];
	a[i] = 0;
	return GetModuleHandleA(a);
}
W static u32 LoadLibraryExA(const char *n, HANDLE f, u32 how) { (void)f, (void)how; teb->error = 0; return mod_handle(load_module(n)); }
W static u32 LoadLibraryA(const char *n)
{
	teb->error = 0;
	u32 h = mod_handle(load_module(n));
	if (!h || cdlog) note("win: LoadLibrary %s: %s (%u)", n, h ? "there" : "not there", (unsigned)teb->error);
	return h;
}
W static u32 FreeLibrary(u32 h)
{
	struct module *m = of_handle(h);
	if (m)
		unload_module(m);
	return m != NULL;
}
W static u32 GetProcAddress(u32 h, const char *n)
{
	struct module *m = of_handle(h);
	u32 r = m ? proc_addr(m, n) : 0;
	if (r && tracing && (u32)n > 65535)
		note("  look up %s", n);
	if (!r)
		note("win: asked %s for %s: not there", m ? m->path : "?", (u32)n < 65536 ? "a number" : n);
	return r ? r : fail(127);
}

static char env[2048];
static char *find_env(const char *n)
{
	size_t l = strlen(n);
	for (char *p = env; *p; p += strlen(p) + 1)
		if (!strncasecmp(p, n, l) && p[l] == '=')
			return p;
	return NULL;
}
static const char *win_env_all(void) { return env; }
W static u32 GetTempFileNameA(const char *dir, const char *pre, u32 n, char *to)
{
	static u32 next;
	u32 k = n & 0xFFFF, l = (u32)strlen(dir);
	for (int i = 0; i < 1000; i++) {
		if (!n) k = next = ((next ? next : ticks()) + 1) & 0xFFFF;
		if (!k) continue;
		sprintf(to, "%s%s%.3s%X.TMP", dir, l && dir[l - 1] != '\\' ? "\\" : "", pre ? pre : "", (unsigned)k);
		if (n) return k;
		HANDLE h = CreateFileA(to, 0x40000000, 0, NULL, 1, 0, 0);       /* a new one */
		if (h != INVALID) return CloseHandle(h), k;
		if (GetLastError() != 80 && GetLastError() != 183) return 0;
	}
	return 0;
}
W static u32 OpenFile(const char *n, u8 *of, u32 how)
{
	char full[260];
	u32 r = 1;
	memset(of, 0, 136), of[0] = 136, of[1] = 1;
	if (GetFullPathNameA(n, sizeof full, full, NULL) && strlen(full) < 128) strcpy((char *)of + 8, full);
	if (how & 0x100) return 1;                      /* only the name */
	if (how & 0x200) r = DeleteFileA(n) ? 1 : INVALID;
	else {
		static const u32 access[4] = { 0x80000000, 0x40000000, 0xC0000000, 0xC0000000 };
		r = CreateFileA(n, access[how & 3], 3, NULL, how & 0x1000 ? 2 : 3, 0, 0);
		if (r != INVALID && how & 0x4000) CloseHandle(r), r = 1;        /* only whether it is there */
	}
	if (r == INVALID) of[2] = (u8)GetLastError();
	return r;
}
/* files as in 16-bit Windows */
W static u32 lopen_(const char *n, u32 how) { u8 of[136]; return OpenFile(n, of, how & 3); }
W static u32 lcreat_(const char *n, u32 attr) { return CreateFileA(n, 0xC0000000, 3, NULL, 2, attr, 0); }
W static u32 lread_(HANDLE h, void *to, u32 n) { u32 got = 0; return ReadFile(h, to, n, &got, NULL) ? got : INVALID; }
W static u32 lwrite_(HANDLE h, const void *from, u32 n)
{
	u32 put = 0;
	if (!n) return SetEndOfFile(h) ? 0 : INVALID;   /* (cuts it off here) */
	return WriteFile(h, from, n, &put, NULL) ? put : INVALID;
}
W static u32 llseek_(HANDLE h, s32 at, u32 how) { return SetFilePointer(h, at, NULL, how); }
W static u32 lclose_(HANDLE h) { return CloseHandle(h) ? 0 : INVALID; }
W static u32 DosDateTimeToFileTime(u32 d, u32 t, u64 *f)
{
	struct systime s = { 0 };
	d &= 0xFFFF, t &= 0xFFFF;
	s.y = (u16)((d >> 9) + 1980), s.m = (u16)(d >> 5 & 15), s.d = (u16)(d & 31);
	s.h = (u16)(t >> 11), s.min = (u16)(t >> 5 & 63), s.s = (u16)((t & 31) * 2);
	*f = to_ft(&s);
	return 1;
}
const char *win_env(const char *n) { char *p = find_env(n); return p ? p + strlen(n) + 1 : ""; }
W static u32 SetEnvironmentVariableA(const char *n, const char *v)
{
	char *p = find_env(n), *e = env;
	if (p) {
		size_t l = strlen(p) + 1;
		memmove(p, p + l, (size_t)(env + sizeof env - p) - l);
	}
	while (*e)
		e += strlen(e) + 1;
	if (!v)
		return 1;
	if ((size_t)(e - env) + strlen(n) + strlen(v) + 4 > sizeof env)
		return fail(8);
	e += sprintf(e, "%s=%s", n, v) + 1;
	*e = 0;
	return 1;
}
W static u32 SetEnvironmentVariableW(const u16 *n, const u16 *v)
{
	char a[128], b[512];
	int i;
	for (i = 0; n[i] && i < 127; i++) a[i] = (char)n[i];
	a[i] = 0;
	for (i = 0; v && v[i] && i < 511; i++) b[i] = (char)v[i];
	b[i] = 0;
	return SetEnvironmentVariableA(a, v ? b : NULL);
}
W static u32 GetEnvironmentVariableA(const char *n, char *to, u32 room)
{
	char *p = find_env(n);
	return p ? give(to, room, p + strlen(n) + 1) : fail(203);
}
W static char *GetEnvironmentStrings(void)
{
	if (!env[0]) {
		SetEnvironmentVariableA("PATH", "C:\\WINDOWS;C:\\WINDOWS\\SYSTEM");
		SetEnvironmentVariableA("TEMP", "C:\\");
		SetEnvironmentVariableA("windir", "C:\\WINDOWS");
	}
	return env;
}
W static u32 GetComputerNameA(char *to, u32 *n) { strncpy(to, "GEM4X86", *n); *n = 7; return 1; }

/* ---- a few with 16-bit characters, for libraries that ask for them on a Windows 98 as well ------- */
W static u32 GetLocaleInfoA(u32 lc, u32 what, char *to, u32 room);
W static u32 GetModuleFileNameA(u32 h, char *to, u32 room);
static u32 widen(const char *s, u16 *to, u32 room)
{
	u32 n = (u32)strlen(s);
	if (n >= room) return n + 1;
	for (u32 i = 0; i <= n; i++) to[i] = (u8)s[i];
	return n;
}
W static u32 CompareStringW(u32 lc, u32 how, const u16 *a, s32 na, const u16 *b, s32 nb)
{
	(void)lc;
	if (na < 0) for (na = 0; a[na]; na++) ;
	if (nb < 0) for (nb = 0; b[nb]; nb++) ;
	for (s32 i = 0; i < na && i < nb; i++) {
		int x = a[i], y = b[i], u = x < 256 ? toupper(x) : x, v = y < 256 ? toupper(y) : y;
		if (u != v) return u < v ? 1 : 3;
		if (x != y && !(how & 1)) {             /* small letters come first, if nothing else decides */
			for (s32 k = i + 1; k < na && k < nb; k++) {
				int p = a[k] < 256 ? toupper(a[k]) : a[k], q = b[k] < 256 ? toupper(b[k]) : b[k];
				if (p != q) return p < q ? 1 : 3;
			}
			return na != nb ? na < nb ? 1 : 3 : x > y ? 1 : 3;
		}
	}
	return na == nb ? 2 : na < nb ? 1 : 3;
}
W static u32 GetLocaleInfoW(u32 lc, u32 what, u16 *to, u32 room)
{
	char t[128];
	if (what & 0x20000000) return GetLocaleInfoA(lc, what, (char *)to, room * 2) ? 2 : 0;   /* a number */
	u32 n = GetLocaleInfoA(lc, what, t, sizeof t);
	if (!n || !room) return n;
	if (n > room) return fail(122);
	(void)widen(t, to, room);
	return n;
}
W static u32 GetModuleFileNameW(u32 h, u16 *to, u32 room) { char t[264]; return GetModuleFileNameA(h, t, sizeof t) ? widen(t, to, room) : 0; }
W static u32 GetCurrentDirectoryW(u32 room, u16 *to) { char t[264]; (void)GetCurrentDirectoryA(sizeof t, t); return widen(t, to, room); }

/* ---- threads: one, so far -------------------------------------------------------------------- */

W static u32 inc(s32 *p) { return (u32)__sync_add_and_fetch(p, 1); }
W static u32 dec(s32 *p) { return (u32)__sync_sub_and_fetch(p, 1); }
W static u32 InterlockedExchange(u32 *p, u32 v) { return __sync_lock_test_and_set(p, v); }
static u32 slots;
W static u32 TlsAlloc(void)
{
	for (u32 i = 0; i < 32; i++)
		if (!(slots >> i & 1)) {
			slots |= 1u << i;
			teb->slots[i] = NULL;
			return i;
		}
	return INVALID;
}
W static u32 TlsFree(u32 i) { slots &= ~(1u << i); return 1; }
W static void *TlsGetValue(u32 i) { teb->error = 0; return i < 64 ? teb->slots[i] : NULL; }
W static u32 TlsSetValue(u32 i, void *v) { return i < 64 ? teb->slots[i] = v, 1 : 0; }
W static HANDLE CreateEventA(void *sec, u32 manual, u32 set, const char *n)
{
	(void)sec, (void)n;
	HANDLE h = handle_new(H_EVENT, 0, NULL);
	struct handle *p = h ? handle_get(h, H_EVENT) : NULL;
	teb->error = 0;
	if (p) p->a = set != 0, p->b = manual != 0;
	return h;
}
W static u32 SetEvent(HANDLE h) { struct handle *p = handle_get(h, H_EVENT); if (p) p->a = 1; return p != NULL; }
W static u32 ResetEvent(HANDLE h) { struct handle *p = handle_get(h, H_EVENT); if (p) p->a = 0; return p != NULL; }
W static void OutputDebugStringA(const char *s) { note("win: \"%s\"", s); }
W static u32 IsProcessorFeaturePresent(u32 f) { return f == 8 || f == 2; }      /* its clock; CMPXCHG8B */
W static u32 UnhandledExceptionFilter(void *p) { (void)p; return 1; }
/* A driver: \\.\NAME opened by CreateFile */
W static u32 DeviceIoControl(HANDLE h, u32 code, void *in, u32 nin, void *out, u32 nout, u32 *got, void *over)
{
	struct handle *p = handle_get(h, 0);
	(void)over;
	if (p && p->kind == H_RAWCD)
		return cd_ioctl(p->p, code, in, nin, out, nout, got);
	if (p && p->kind == H_DEVICE)
		return driver_ioctl(p->p, code, in, nin, out, nout, got);
	(void)in, (void)out;
	note("win: DeviceIoControl %s %x, %u in, %u out", p && p->p ? (char *)p->p : "?", (unsigned)code, (unsigned)nin, (unsigned)nout);
	if (got) *got = 0;
	return fail(1);
}
W static HANDLE CreateMutexA(void *sec, u32 own, const char *n)
{
	(void)sec, (void)n;
	HANDLE h = handle_new(H_MUTEX, 0, NULL);
	struct handle *p = h ? handle_get(h, 0) : NULL;
	if (p && own) p->a = teb->tid, p->b = 1;
	teb->error = 0;
	return h;
}
W static u32 ReleaseMutex(HANDLE h) { struct handle *p = handle_get(h, H_MUTEX); if (p && p->a == teb->tid && !--p->b) p->a = 0; return p != NULL; }
W static HANDLE CreateSemaphoreA(void *sec, u32 now, u32 most, const char *n) { (void)sec, (void)most, (void)n; HANDLE h = handle_new(H_SEMAPHORE, 0, NULL); if (h) handle_get(h, 0)->a = now; teb->error = 0; return h; }
W static u32 ReleaseSemaphore(HANDLE h, u32 n, u32 *was) { struct handle *p = handle_get(h, H_SEMAPHORE); if (!p) return 0; if (was) *was = p->a; p->a += n; return 1; }
W static u32 PulseEvent(HANDLE h) { struct handle *p = handle_get(h, H_EVENT); if (!p) return 0; p->a = 1; for (int i = 0; i < nthreads; i++) strands_turn(); p->a = 0; return 1; }
int handle_ready(HANDLE h)
{
	struct handle *p = handle_get(h, 0);
	if (!p) return 0;
	if (p->kind == H_EVENT) {
		int set = p->a != 0;
		if (set && !p->b) p->a = 0;             /* one that resets itself */
		return set;
	}
	if (p->kind == H_THREAD) {                      /* another program's only one, so far */
		struct handle *q = p;
		return ended(q);
	}
	if (p->kind == H_MUTEX) {                       /* a: its thread, b: how often */
		if (p->a && p->a != teb->tid) return 0;
		p->a = teb->tid, p->b++;
		return 1;
	}
	if (p->kind == H_SEMAPHORE) return p->a ? p->a--, 1 : 0;
	return p->kind != H_PROCESS || ended(p);
}
W static u32 WaitForSingleObject(HANDLE h, u32 ms)
{
	struct handle *p = handle_get(h, 0);
	u32 t0 = ticks();
	if (!p) return INVALID;
	if (p->kind == H_EVENT && ms == INVALID && nthreads == 1) return 0;     /* nobody else would set it */
	while (!handle_ready(h)) {
		if (ms != INVALID && ticks() - t0 >= ms)
			return 258;                     /* WAIT_TIMEOUT */
		relax(10);
	}
	busy();
	return 0;
}
W static u32 WaitForMultipleObjects(u32 n, const HANDLE *h, u32 all, u32 ms)
{
	u32 t0 = ticks();
	for (;;) {
		u32 good = 0, first = n;
		for (u32 i = 0; i < n; i++)
			if (handle_ready(h[i])) { good++; if (first == n) first = i; }
		if (all ? good == n : good != 0) return busy(), all ? 0 : first;
		if (ms != INVALID && ticks() - t0 >= ms) return 258;
		relax(10);
	}
}

/* ---- languages: code page 1252, English ------------------------------------------------------- */

W static u32 GetACP(void) { return 1252; }
W static u32 GetOEMCP(void) { return 437; }
W static u32 GetCPInfo(u32 cp, u32 *i) { (void)cp; memset(i, 0, 20); i[0] = 1; i[1] = '?'; return 1; }
W static u32 IsValidLocale(u32 id, u32 how) { (void)how; return (id & 0x3FF) == 9; }     /* English */
W static u32 EnumSystemLocalesA(u32 fn, u32 how) { (void)how; (void)callw(fn, 1, (u32)"00000409"); return 1; }
W static int GetDateFormatA(u32 id, u32 how, const struct systime *t, const char *fmt, char *to, int n)
{
	struct systime now;
	char b[32];
	(void)id, (void)how, (void)fmt;
	if (!t) GetLocalTime(&now), t = &now;
	int l = snprintf(b, sizeof b, "%u/%u/%u", (unsigned)t->m, (unsigned)t->d, (unsigned)t->y) + 1;
	if (n) give(to, (u32)n, b);
	return l;
}
W static void FatalAppExitA(u32 n, const char *text) { (void)n; trouble("%s", text); }
W static u32 IsValidCodePage(u32 cp) { return cp == 1252 || cp == 437; }
W static u32 GetUserDefaultLangID(void) { return 0x409; }
W static u32 GetLocaleInfoA(u32 lc, u32 what, char *to, u32 room)
{
	(void)lc;
	const char *s = "";
	switch (what & 0xFFFF) {
	case 1: s = "0409"; break;
	case 2: case 0x1001: s = "English"; break;
	case 3: s = "ENU"; break;
	case 0x1004: s = "1252"; break;
	case 11: s = "437"; break;
	case 14: s = "."; break;
	case 15: s = ","; break;
	}
	u32 n = (u32)strlen(s) + 1;
	if (!room)
		return n;
	if (n > room)
		return fail(122);
	strcpy(to, s);
	return n;
}
static int lower(int c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? c + 32 : c; }
static int upper(int c) { return (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? c - 32 : c; }
static u16 ctype1(int c)
{
	u16 t = 0;
	if (upper(c) != c || c == 0xDF) t |= 2;
	else if (lower(c) != c) t |= 1;
	if (t) t |= 0x100;
	if (c >= '0' && c <= '9') t |= 4;
	if (c == ' ' || (c >= 9 && c <= 13) || c == 0xA0) t |= 8;
	if (c < 32 || c == 127) t |= 0x20;
	if (c == ' ' || c == 9 || c == 0xA0) t |= 0x40;
	if ((c >= '0' && c <= '9') || (upper(c) >= 'A' && upper(c) <= 'F' && c < 128)) t |= 0x80;
	if (c > 32 && c != 127 && !(t & 0x107) && c != 0xA0) t |= 0x10;
	return t;
}
W static u32 GetStringTypeA(u32 lc, u32 what, const u8 *s, s32 n, u16 *to)
{
	(void)lc;
	if (n < 0) n = (s32)strlen((const char *)s) + 1;
	for (s32 i = 0; i < n; i++) to[i] = what == 1 ? ctype1(s[i]) : 0;
	return 1;
}
W static u32 GetStringTypeW(u32 what, const u16 *s, s32 n, u16 *to)
{
	if (n < 0) for (n = 1; s[n - 1]; n++) ;
	for (s32 i = 0; i < n; i++) to[i] = what == 1 && s[i] < 256 ? ctype1(s[i]) : 0;
	return 1;
}
W static u32 LCMapStringA(u32 lc, u32 what, const u8 *s, s32 n, u8 *to, s32 room)
{
	(void)lc;
	if (n < 0) n = (s32)strlen((const char *)s) + 1;
	if (!room) return (u32)n;
	if (n > room) return fail(122);
	for (s32 i = 0; i < n; i++) to[i] = (u8)(what & 0x100 ? lower(s[i]) : what & 0x200 ? upper(s[i]) : s[i]);
	return (u32)n;
}
W static u32 LCMapStringW(u32 lc, u32 what, const u16 *s, s32 n, u16 *to, s32 room)
{
	(void)lc;
	if (n < 0) for (n = 1; s[n - 1]; n++) ;
	if (!room) return (u32)n;
	if (n > room) return fail(122);
	for (s32 i = 0; i < n; i++) to[i] = s[i] > 255 ? s[i] : (u16)(what & 0x100 ? lower(s[i]) : what & 0x200 ? upper(s[i]) : s[i]);
	return (u32)n;
}
W static u32 CompareStringA(u32 lc, u32 how, const u8 *a, s32 na, const u8 *b, s32 nb)
{
	(void)lc;
	if (na < 0) na = (s32)strlen((const char *)a);
	if (nb < 0) nb = (s32)strlen((const char *)b);
	for (s32 i = 0; i < na || i < nb; i++) {
		int x = i < na ? a[i] : -1, y = i < nb ? b[i] : -1;
		if (how & 1 && x > 0 && y > 0) x = lower(x), y = lower(y);
		if (x != y) return x < y ? 1 : 3;
	}
	return 2;
}
static const u16 cp1252[32] = { 0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
	0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178 };
W static u32 MultiByteToWideChar(u32 cp, u32 f, const u8 *s, s32 n, u16 *to, s32 room)
{
	if (!s)
		return fail(87);
	(void)cp, (void)f;
	if (n < 0) n = (s32)strlen((const char *)s) + 1;
	if (!room) return (u32)n;
	if (n > room) return fail(122);
	for (s32 i = 0; i < n; i++) to[i] = s[i] >= 0x80 && s[i] < 0xA0 ? cp1252[s[i] - 0x80] : s[i];
	return (u32)n;
}
W static u32 WideCharToMultiByte(u32 cp, u32 f, const u16 *s, s32 n, u8 *to, s32 room, const char *def, u32 *used)
{
	if (!s)
		return fail(87);
	(void)cp, (void)f;
	u32 u = 0;
	if (n < 0) for (n = 1; s[n - 1]; n++) ;
	if (!room) return (u32)n;
	if (n > room) return fail(122);
	for (s32 i = 0; i < n; i++) {
		int c = s[i] < 256 && (s[i] < 0x80 || s[i] >= 0xA0) ? s[i] : -1;
		for (int k = 0; c < 0 && k < 32; k++)
			if (cp1252[k] == s[i]) c = 0x80 + k;
		if (c < 0) c = def ? *def : '?', u = 1;
		to[i] = (u8)c;
	}
	if (used) *used = u;
	return (u32)n;
}
W static u32 FormatMessageA(u32 f, const void *src, u32 id, u32 lang, char *to, u32 room, void *args)
{
	(void)src, (void)lang, (void)args;
	char s[64];
	sprintf(s, id == 2 ? "The file is not there" : id == 5 ? "It is not allowed" : id == 112 ? "The disk is full" : "Error %u", (unsigned)id);
	if (f & 0x100) {                        /* it wants the memory from us */
		char *p = GlobalAlloc(0, 64);
		*(char **)(void *)to = p;
		return p ? give(p, 64, s) : 0;
	}
	return give(to, room, s);
}
W static s32 MulDiv(s32 a, s32 b, s32 c)
{
	if (!c) return -1;
	int64_t p = (int64_t)a * b, h = (c < 0 ? -(int64_t)c : c) / 2;
	return (s32)((p < 0) == (c < 0) || !p ? (p < 0 ? p - h : p + h) / c : (p < 0 ? p - h : p + h) / c);
}
W static u32 zero0(void) { return 0; }
W static u32 zero1(u32 a) { (void)a; return 0; }
W static u32 zero2(u32 a, u32 b) { (void)a, (void)b; return 0; }

W void RaiseException(u32 code, u32 flags, u32 n, const u32 *info);
W u32 RtlUnwind(void *to, u32 ip, struct exrec *r, u32 value);

void gem_end(void);
void reg_save(void);
void win_exit(int code)
{
	static int once;
	if (!once++)
		for (struct module *m = modules; m; m = m->next)
			if (m->started && m->entry && !m->driver)
				(void)callw(m->entry, 3, (u32)m->base, 0u, 1u);
	reg_save();
	gem_end();
	(void)Pterm((short)code);
	for (;;)
		;
}

void kernel_init(void);
void kernel_init(void)
{
	for (int i = 0; i < 3; i++)
		hs[i + 1] = (struct handle){ H_FILE, i, NULL, 0, 0 };
	char *to = env;
	for (const char *e = (const char *)_base->p_env; e && *e; e += strlen(e) + 1)   /* a Windows program's child inherits */
		if (!strncmp(e, "W:", 2) && strlen(e) + 2 < (size_t)(env + sizeof env - to))
			to += strlen(strcpy(to, e + 2)) + 1;
	*to = 0;
	(void)GetEnvironmentStrings();
}

#define F(n) { #n, n }
/* Resources: what is found is where it is, with its size remembered */
W static u32 zero0_(u32 r) { (void)r; return 0; }
static struct { const u8 *p; u32 n; } found[64];
W static u32 FindResourceA(u32 inst, const char *n, const char *type)
{
	u32 k = (u32)type, size = 0;
	if ((u32)n > 65535 && *n == '#') n = (const char *)(u32)atoi(n + 1);
	if (k > 65535 && *type == '#') k = (u32)atoi(type + 1);
	const u8 *p = resource(inst, k, n, &size);
	if (!p) return fail(1812);
	int f = 0;
	for (int i = 0; i < 64; i++) if (found[i].p == p || !found[i].p) { f = i; break; }
	found[f].p = p, found[f].n = size;
	return (u32)p;
}
W static u32 SizeofResource(u32 inst, u32 r) { (void)inst; for (int i = 0; i < 64; i++) if ((u32)found[i].p == r) return found[i].n; return 0; }
W static u32 LoadResource(u32 inst, u32 r) { (void)inst; return r; }
W static u32 LockResource(u32 r) { return r; }
W static u32 FileTimeToDosDateTime(const u64 *f, u16 *d, u16 *t)
{
	struct systime s;
	from_ft(*f, &s);
	if (s.y < 1980 || s.y > 2107) return fail(87);
	*d = (u16)((s.y - 1980) << 9 | s.m << 5 | s.d), *t = (u16)(s.h << 11 | s.min << 5 | s.s / 2);
	return 1;
}
W static u32 MoveFileExA(const char *a, const char *b, u32 how)
{
	if (how & 4) { note("win: at the next start: %s -> %s (not done)", a, b ? b : "nothing"); return 1; }
	if (!b) return DeleteFileA(a);
	if (how & 1) (void)DeleteFileA(b);
	return MoveFileA(a, b);
}
W static u32 GetShortPathNameA(const char *n, char *to, u32 room)       /* (the long one does as well everywhere here) */
{
	return GetFileAttributesA(n) == INVALID ? 0 : give(to, room, n);
}
W static void *GlobalReAlloc(void *p, u32 n, u32 how) { return how & 0x80 ? p : (void *)HeapReAlloc(0, how & 0x40 ? 8 : 0, p, n); }
W static u32 GetVolumeInformationA(const char *root, char *name, u32 room, u32 *serial, u32 *most, u32 *flags, char *fs, u32 fsroom)
{
	char full[264], pat[8] = "C:\\*.*";
	_DTA dta, *was = Fgetdta();
	full_name(root ? root : ".", full);
	pat[0] = full[0];
	Fsetdta(&dta);
	long r = Fsfirst(pat, 8);
	Fsetdta(was);
	if (r < 0 && r != -33 && r != -49) return bad(r);
	char l[16];
	int k = 0;
	for (const char *p = dta.dta_name; r >= 0 && *p && k < 12; p++) if (*p != '.' || k != 8) l[k++] = *p;
	l[k] = 0;
	int cd = GetDriveTypeA(pat) == 5;
	char v[36];
	if (cd && (trap_14_wll(0x560D, 0L, 0L) & 255) == toupper(pat[0]) - 'A' && trap_14_wll(0x560D, 3L, (long)v) >= 0) l[0] = 0;
	else strcpy(v, l);
	u32 h = 0;
	for (int i = 0; v[i]; i++) h = h * 33 + (u8)v[i];
	if (name) (void)give(name, room, v);
	if (serial) *serial = h ^ 0x19990000u;
	if (most) *most = 255;
	if (flags) *flags = 6;
	if (fs) (void)give(fs, fsroom, cd ? "CDFS" : "FAT32");
	return 1;
}
W static u32 IsDBCSLeadByte(u32 c) { (void)c; return 0; }
W static u32 WinExec(const char *line, u32 show)
{
	u32 pi[4];
	(void)show;
	char *l = strdup(line);
	u32 r = l ? CreateProcessA(NULL, l, NULL, NULL, 0, 0, NULL, NULL, NULL, pi) : 0;
	free(l);
	if (!r) return 2;
	CloseHandle(pi[0]), CloseHandle(pi[1]);
	return 33;
}
W static u32 global_size(const void *p) { return p ? HeapSize(0, 0, p) : 0; }
/* .INI files */
static char *ini_read(const char *n, char *full, long *size)
{
	if (strchr(n, '\\') || strchr(n, ':')) full_name(n, full);
	else snprintf(full, 264, "C:\\WINDOWS\\%s", n);
	long f = Fopen(full, 0), s = 0;
	char *b;
	if (f >= 0) s = Fseek(0, (short)f, 2), (void)Fseek(0, (short)f, 0);
	if ((b = malloc((size_t)s + 2))) {
		if (f >= 0) s = Fread((short)f, s, b);
		b[s < 0 ? 0 : s] = 0;
	}
	if (f >= 0) (void)Fclose((short)f);
	*size = s;
	return b;
}
static char *ini_line(char *p, char **next) { char *e = p + strcspn(p, "\r\n"); *next = e + strspn(e, "\r\n"); return e; }
static char *ini_section(char *b, const char *sec)      /* behind its line, or NULL */
{
	size_t l = strlen(sec);
	for (char *p = b, *n; *p; p = n) {
		(void)ini_line(p, &n);
		if (*p == '[' && !strncasecmp(p + 1, sec, l) && p[1 + l] == ']') return n;
	}
	return NULL;
}
W static u32 GetPrivateProfileStringA(const char *sec, const char *key, const char *def, char *to, u32 room, const char *file)
{
	char full[264];
	long size;
	u32 k = 0;
	if (!room) return 0;
	char *b = ini_read(file ? file : "WIN.INI", full, &size), *p = b && sec ? ini_section(b, sec) : b, *n;
	if (sec && key) {
		size_t l = strlen(key);
		for (; p && *p && *p != '['; p = n) {
			char *e = ini_line(p, &n), *v = p + l;
			if (strncasecmp(p, key, l)) continue;
			while (*v == ' ' || *v == '\t') v++;
			if (*v != '=') continue;
			for (v++; *v == ' ' || *v == '\t'; v++) ;
			while (e > v && (e[-1] == ' ' || e[-1] == '\t')) e--;
			if (e - v > 1 && (*v == '"' || *v == '\'') && e[-1] == *v) v++, e--;
			for (; v < e && k + 1 < room; v++) to[k++] = *v;
			to[k] = 0;
			free(b);
			return k;
		}
		free(b);
		return give(to, room, def ? def : "") ? (u32)strlen(to) : 0;
	}
	for (; p && *p; p = n) {                        /* all keys, or all sections */
		char *e = ini_line(p, &n);
		if (sec && *p == '[') break;
		if (!sec && *p != '[') continue;
		char *a = sec ? p : p + 1, *z = sec ? memchr(p, '=', (size_t)(e - p)) : memchr(p, ']', (size_t)(e - p));
		if (!z) continue;
		while (sec && z > a && z[-1] == ' ') z--;
		for (; a < z && k + 2 < room; a++) to[k++] = *a;
		if (k + 2 <= room) to[k++] = 0;
	}
	to[k < room ? k : room - 1] = 0;
	free(b);
	return k;
}
W static u32 GetPrivateProfileIntA(const char *sec, const char *key, int def, const char *file)
{
	char v[32];
	return GetPrivateProfileStringA(sec, key, "", v, sizeof v, file) ? (u32)atoi(v) : (u32)def;
}
W static u32 WritePrivateProfileStringA(const char *sec, const char *key, const char *val, const char *file)
{
	char full[264];
	long size;
	if (!sec) return 1;                             /* (nothing is kept in memory) */
	char *b = ini_read(file ? file : "WIN.INI", full, &size), *at = b ? ini_section(b, sec) : NULL, *cut, *n;
	if (!b) return fail(8);
	cut = at;                                       /* [at, cut) goes, the new line comes in its place */
	int fresh = !at, found = 0;
	if (fresh) at = cut = b + strlen(b);
	else if (!key) {                                /* the whole section */
		while (*cut && *cut != '[') (void)ini_line(cut, &n), cut = n;
		for (at--; at > b && at[-1] != '\n' && at[-1] != '\r'; at--) ;
		while (at > b && *at != '[') { for (at--; at > b && at[-1] != '\n' && at[-1] != '\r'; at--) ; }
	} else {
		size_t l = strlen(key);
		char *p = at;
		for (; *p && *p != '['; p = n) {
			(void)ini_line(p, &n);
			char *v = p + l;
			if (strncasecmp(p, key, l)) continue;
			while (*v == ' ' || *v == '\t') v++;
			if (*v == '=') { at = p, cut = n, found = 1; break; }
		}
		if (!found) at = cut = p;
	}
	long f = Fcreate(full, 0);
	if (f < 0) { free(b); return bad(f); }
	(void)Fwrite((short)f, at - b, b);
	if (at > b && at[-1] != '\n') (void)Fwrite((short)f, 2, "\r\n");
	if (key && val) {
		char *l = malloc(strlen(sec) + strlen(key) + strlen(val) + 12);
		if (l) (void)Fwrite((short)f, fresh ? sprintf(l, "[%s]\r\n%s=%s\r\n", sec, key, val) : sprintf(l, "%s=%s\r\n", key, val), l);
		free(l);
	}
	(void)Fwrite((short)f, (long)strlen(cut), cut);
	(void)Fclose((short)f);
	free(b);
	return 1;
}
W static u32 WriteProfileStringA(const char *s, const char *k, const char *v) { return WritePrivateProfileStringA(s, k, v, "WIN.INI"); }
W static u32 GetProfileStringA(const char *s, const char *k, const char *d, char *to, u32 n) { return GetPrivateProfileStringA(s, k, d, to, n, "WIN.INI"); }
W static u32 GetProfileIntA(const char *s, const char *k, int d) { return GetPrivateProfileIntA(s, k, d, "WIN.INI"); }
/* The folders in a folder (its path ends in \\), sorted: names, one after the other, to be freed */
int list_folders(const char *path, char **names)
{
	char pat[270];
	u32 d[80];
	int n = 0;
	char *b = malloc(256 * 128);
	*names = b;
	if (!b) return 0;
	snprintf(pat, sizeof pat, "%s*.*", path);
	u32 h = FindFirstFileA(pat, (void *)d);
	if (h == INVALID) return 0;
	do {
		const char *t = (const char *)(d + 11);
		if (d[0] & 16 && !(d[0] & 2) && strcmp(t, ".") && strcmp(t, "..") && n < 256) snprintf(b + 128 * n, 128, "%s", t), n++;
	} while (FindNextFileA(h, (void *)d));
	CloseHandle(h);
	for (int i = 1; i < n; i++)
		for (int j = i; j && strcasecmp(b + 128 * (j - 1), b + 128 * j) > 0; j--) {
			char x[128];
			memcpy(x, b + 128 * j, 128), memcpy(b + 128 * j, b + 128 * (j - 1), 128), memcpy(b + 128 * (j - 1), x, 128);
		}
	return n;
}
W static u32 SleepEx(u32 ms, u32 al) { (void)al; Sleep(ms); return 0; }
W static u32 DisableThreadLibraryCalls(u32 h) { struct module *m = of_handle(h); if (m) m->nothreads = 1; return m != NULL; }
W static u32 LoadModule(const char *n, void *p) { (void)n, (void)p; return 2; }
W static u32 GetPrivateProfileSectionA(const char *sec, char *to, u32 room, const char *file)   /* its lines, one after the other */
{
	char full[264];
	long size;
	u32 k = 0;
	if (room < 2) return 0;
	char *b = ini_read(file, full, &size), *n;
	for (char *p = b ? ini_section(b, sec) : NULL; p && *p && *p != '['; p = n) {
		char *e = ini_line(p, &n);
		if (*p == ';') continue;
		for (; p < e && k + 2 < room; p++) to[k++] = *p;
		if (k + 2 <= room) to[k++] = 0;
	}
	to[k] = 0;
	free(b);
	return k ? k - 1 : 0;
}
W static u32 WritePrivateProfileSectionA(const char *sec, const char *lines, const char *file)
{
	(void)WritePrivateProfileStringA(sec, NULL, NULL, file);
	for (; lines && *lines; lines += strlen(lines) + 1) {
		const char *eq = strchr(lines, '=');
		char key[256];
		if (!eq || eq - lines > 255) continue;
		sprintf(key, "%.*s", (int)(eq - lines), lines);
		if (!WritePrivateProfileStringA(sec, key, eq + 1, file)) return 0;
	}
	return 1;
}
W static u32 GetProfileSectionA(const char *s, char *to, u32 room) { return GetPrivateProfileSectionA(s, to, room, "WIN.INI"); }
W static u32 WriteProfileSectionA(const char *s, const char *l) { return WritePrivateProfileSectionA(s, l, "WIN.INI"); }
W static u32 GlobalCompact(u32 n) { (void)n; long r = Mxalloc(-1L, 3); return r > 0 ? (u32)r : 0; }
W static u32 no_console2(u32 h, u32 a) { (void)h, (void)a; return 0; }
W static u32 lstrlenW(const u16 *s) { u32 n = 0; while (s && s[n]) n++; return n; }
W static HANDLE OpenProcess(u32 access, u32 inherit, u32 pid) { (void)access, (void)inherit; return pid ? handle_new(H_PROCESS, (int)pid, NULL) : fail(87); }
struct fn kernel32_fns[] = {
	F(OpenProcess),
	F(GetPrivateProfileSectionA), F(WritePrivateProfileSectionA), F(GetProfileSectionA), F(WriteProfileSectionA), F(GlobalCompact), { "SetConsoleTextAttribute", no_console2 }, { "GetConsoleScreenBufferInfo", no_console2 }, F(lstrlenW),
	F(SleepEx), F(DisableThreadLibraryCalls), F(LoadModule), F(FileTimeToDosDateTime), F(MoveFileExA), F(GetShortPathNameA), F(GlobalReAlloc), F(GetVolumeInformationA), F(IsDBCSLeadByte), F(WinExec), F(GetPrivateProfileStringA), F(GetPrivateProfileIntA),
	F(WritePrivateProfileStringA), F(WriteProfileStringA), { "GlobalSize", global_size }, { "LocalSize", global_size }, { "LocalReAlloc", GlobalReAlloc },
	F(CloseHandle), F(lstrlenA), F(lstrcpyA), F(lstrcatA), F(lstrcpynA), F(lstrcmpA), F(lstrcmpiA),
	{ "lstrlen", lstrlenA }, { "lstrcpy", lstrcpyA }, { "lstrcat", lstrcatA }, { "lstrcpyn", lstrcpynA }, { "lstrcmp", lstrcmpA }, { "lstrcmpi", lstrcmpiA }, F(GetModuleHandleW), F(GetProcessWorkingSetSize), F(GetExitCodeProcess), F(SetEndOfFile), F(CompareStringA), F(CompareStringW), F(GetLocaleInfoW), F(GetModuleFileNameW), F(GetCurrentDirectoryW), F(CopyFileA), F(CreateDirectoryA), F(CreateFileA), F(CreateMutexA), F(ReleaseMutex), F(CreateSemaphoreA), F(ReleaseSemaphore), F(PulseEvent), F(DeleteFileA), F(ExitProcess),
	F(FileTimeToSystemTime), F(FindFirstFileA), F(FindNextFileA), F(FormatMessageA), F(FreeLibrary), F(GetACP), F(GetCPInfo), F(GetCommandLineA),
	F(GetCommandLineW), F(GetComputerNameA), F(GetCurrentDirectoryA), F(GetCurrentProcess), F(GetCurrentProcessId), F(GetCurrentThread), F(GetCurrentThreadId),
	F(GetDiskFreeSpaceA), F(GetDriveTypeA), F(GetEnvironmentStrings), F(GetEnvironmentVariableA), F(GetFileAttributesA), F(GetFileInformationByHandle),
	F(GetFileSize), F(GetFileType), F(GetFullPathNameA), F(GetLastError), F(GetLocalTime), F(GetLocaleInfoA), F(GetLogicalDrives), F(GetModuleFileNameA),
	F(GetModuleHandleA), F(GetOEMCP), F(GetProcAddress), F(GetProcessHeap), F(GetStartupInfoA), F(GetStdHandle), F(GetStringTypeA), F(GetStringTypeW),
	F(FindResourceA), F(SizeofResource), F(LoadResource), F(LockResource), { "FreeResource", zero0_ }, F(GetTempFileNameA), F(GetDiskFreeSpaceExA), F(OpenFile), { "_lopen", lopen_ }, { "_lcreat", lcreat_ }, { "_lread", lread_ }, { "_lwrite", lwrite_ }, { "_hread", lread_ }, { "_hwrite", lwrite_ }, { "_llseek", llseek_ }, { "_lclose", lclose_ },
	 F(DosDateTimeToFileTime), F(GetSystemDirectoryA), F(GetSystemInfo), F(GetTempPathA), F(GetTickCount), F(GetTimeZoneInformation), F(GetUserDefaultLangID), F(GetVersion),
	F(GetVersionExA), F(GetWindowsDirectoryA), F(GlobalAlloc), F(GlobalFree), F(GlobalMemoryStatus), F(HeapAlloc), F(HeapCompact), F(HeapCreate), F(HeapFree),
	F(HeapReAlloc), F(HeapSize), F(HeapValidate), F(InterlockedExchange), F(IsBadReadPtr), F(VirtualQuery), F(OpenSemaphoreA), F(DebugBreak), F(IsValidCodePage), F(IsValidLocale), F(EnumSystemLocalesA), F(GetDateFormatA), F(FatalAppExitA), F(LCMapStringA), F(LCMapStringW),
	F(LoadLibraryA), F(MoveFileA), F(MulDiv), F(MultiByteToWideChar), F(QueryPerformanceCounter), F(QueryPerformanceFrequency), F(RaiseException),
	F(ReadFile), F(RemoveDirectoryA), F(RtlUnwind), F(SetCurrentDirectoryA), F(SetEnvironmentVariableA), F(SetEnvironmentVariableW), F(SetFileAttributesA), F(SetFilePointer),
	F(SetFileTime), F(SetHandleCount), F(SetLastError), F(SetLocalTime), F(SetStdHandle), F(Sleep), F(SystemTimeToFileTime), F(TerminateProcess),
	F(CreateProcessA), F(CreateProcessW), F(LoadLibraryW), F(OutputDebugStringW), F(GlobalAddAtomW), F(ReadProcessMemory), F(WriteProcessMemory), F(VirtualProtect), F(VirtualProtectEx), F(FlushInstructionCache), F(GetThreadContext), F(SetThreadContext), F(ResumeThread),
	{ "GetStartupInfoW", GetStartupInfoA }, F(GetFileTime), F(GetLogicalDriveStringsA), F(LoadLibraryExA), F(CreateEventA), F(SetEvent), F(ResetEvent), F(GetProfileIntA), F(GetProfileStringA), F(UnhandledExceptionFilter), F(IsProcessorFeaturePresent), F(OutputDebugStringA), F(DeviceIoControl),
	{ "GetSystemDefaultLCID", GetUserDefaultLangID }, { "GetSystemDefaultLangID", GetUserDefaultLangID }, { "FreeEnvironmentStringsW", yes1 }, F(TlsAlloc), F(TlsFree), F(TlsGetValue), F(TlsSetValue), F(VirtualAlloc), F(VirtualFree), F(WaitForSingleObject), F(WaitForMultipleObjects), F(WideCharToMultiByte), F(WriteFile),
	{ "FileTimeToLocalFileTime", same_time }, { "LocalFileTimeToFileTime", same_time }, { "FindClose", CloseHandle }, { "FlushFileBuffers", yes1 },
	{ "FreeEnvironmentStringsA", yes1 }, { "GetEnvironmentStringsA", GetEnvironmentStrings }, { "GetSystemTime", GetLocalTime }, { "GetUserDefaultLCID", GetUserDefaultLangID },
	{ "HeapDestroy", yes1 }, { "InterlockedDecrement", dec }, { "InterlockedIncrement", inc }, { "IsBadCodePtr", zero1 }, { "IsBadWritePtr", IsBadReadPtr },
	{ "LocalAlloc", GlobalAlloc }, { "LocalFree", GlobalFree }, { "LockFile", yes5 }, { "UnlockFile", yes5 }, { "SetConsoleCtrlHandler", zero2 },
	{ "SetErrorMode", zero1 }, { "SetUnhandledExceptionFilter", zero1 }, { "GetEnvironmentStringsW", zero0 },
};
const int kernel32_n = sizeof kernel32_fns / sizeof *kernel32_fns;
