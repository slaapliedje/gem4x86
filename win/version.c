/* VERSION.DLL, and what loaders and protections ask of KERNEL32 beyond the ordinary: files and named memory mapped,
 * drivers spoken to. Named memory is known to the kernel (X_WINSHARE), so that several programs find it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "win.h"
#define X_WINSHARE 0x5615
#define F(n) { #n, n }

static u32 r32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u32 r16(const u8 *p) { return (u32)(p[0] | p[1] << 8); }

/* ---- the version of a file: its resource of type 16 ----------------------------------------- */
static u8 *version_of(const char *name, u32 *size)
{
	u8 h[4096], *got = NULL;
	long fd = Fopen(name, 0), n;
	if (fd < 0) { (void)fail(2); return NULL; }
	n = Fread((short)fd, (long)sizeof h, h);
	u32 pe = n > 64 && h[0] == 'M' && h[1] == 'Z' ? r32(h + 60) : 0;
	if (pe && pe < sizeof h - 1024 && r32(h + pe) == 0x4550) {
		const u8 *o = h + pe + 24, *s = o + r16(h + pe + 20);
		u32 rva = r32(o + 112);
		for (u32 i = 0; rva && i < r16(h + pe + 6) && s < h + sizeof h - 40; i++, s += 40) {
			u32 va = r32(s + 12), len = r32(s + 16);
			if (rva < va || rva >= va + len) continue;
			u8 *b = malloc(len);
			(void)Fseek((long)r32(s + 20), (short)fd, 0);
			if (b && Fread((short)fd, (long)len, b) == (long)len) {
				u32 at = rva - va, e = at;
				int level = 0;
				for (; level < 3; level++) {            /* type 16, its first name, its first language */
					u32 k = r16(b + at + 12) + r16(b + at + 14), i2 = 0;
					e = at + 16;
					while (!level && i2 < k && r32(b + e) != 16) e += 8, i2++;
					if (i2 >= k) break;
					at = rva - va + (r32(b + e + 4) & 0x7FFFFFFF);
				}
				if (level == 3) {
					u32 from = r32(b + at) - va, bytes = r32(b + at + 4);
					if (from + bytes <= len && (got = malloc(bytes)) != NULL) {
						memcpy(got, b + from, bytes);
						*size = bytes;
					}
				}
			}
			free(b);
			break;
		}
	}
	(void)Fclose((short)fd);
	if (!got) (void)fail(1813);                     /* there is no such resource */
	return got;
}
W static u32 GetFileVersionInfoSizeA(const char *n, u32 *zero)
{
	u32 size = 0;
	u8 *v = version_of(n, &size);
	if (zero) *zero = 0;
	free(v);
	return v ? size * 2 : 0;                        /* the second half: strings as VerQueryValueA gives them */
}
W static u32 GetFileVersionInfoA(const char *n, u32 zero, u32 room, u8 *to)
{
	u32 size = 0;
	u8 *v = version_of(n, &size);
	(void)zero;
	if (!v) return 0;
	memset(to, 0, room);
	memcpy(to, v, size < room ? size : room);
	free(v);
	return 1;
}
#define UP4(x) (((x) + 3) & ~3u)
W static u32 VerQueryValueA(u8 *block, const char *path, u8 **to, u32 *len)
{
	u32 at = 0, all = r16(block);
	while (*path) {
		u32 n = 0, k = at + 6, e, found = 0;
		while (*path == '\\') path++;
		while (path[n] && path[n] != '\\') n++;
		if (!n) break;
		while (r16(block + k)) k += 2;                  /* past the key and the value: its children */
		k = UP4(UP4(k + 2) + r16(block + at + 2) * (r16(block + at + 4) ? 2 : 1));
		for (e = at + r16(block + at); k + 6 < e; k = UP4(k + r16(block + k))) {
			u32 i = 0;
			if (!r16(block + k)) break;
			while (i < n && (r16(block + k + 6 + 2 * i) | 32) == (u32)((u8)path[i] | 32)) i++;
			if (i == n && !r16(block + k + 6 + 2 * n)) { found = k; break; }
		}
		if (!found) return fail(1813);
		at = found;
		path += n;
	}
	u32 v = at + 6, n = r16(block + at + 2);
	while (r16(block + v)) v += 2;
	v = UP4(v + 2);
	if (r16(block + at + 4)) {                              /* text: as bytes, in the second half */
		u8 *t = block + all + v / 2;
		for (u32 i = 0; i < n; i++) t[i] = block[v + 2 * i];
		*to = t;
	} else
		*to = block + v;
	if (len) *len = n;
	return 1;
}
W static u32 VerLanguageNameA(u32 id, char *to, u32 room)
{
	static const struct { u16 id; const char *n; } l[] = { { 0x409, "English (United States)" }, { 0x809, "English (United Kingdom)" }, { 0x407, "German (Standard)" }, { 0x40C, "French (Standard)" },
		{ 0x40A, "Spanish (Traditional Sort)" }, { 0x410, "Italian (Standard)" }, { 0x413, "Dutch (Standard)" }, { 0x41D, "Swedish" }, { 0x406, "Danish" }, { 0x414, "Norwegian (Bokmal)" }, { 0x40B, "Finnish" },
		{ 0x415, "Polish" }, { 0x416, "Portuguese (Brazil)" }, { 0x816, "Portuguese (Portugal)" }, { 0x419, "Russian" }, { 0x411, "Japanese" } };
	const char *n = "Language Neutral";
	for (u32 i = 0; i < sizeof l / sizeof *l; i++) if (l[i].id == (id & 0xFFFF)) n = l[i].n;
	if (to && room) snprintf(to, room, "%s", n);
	return (u32)strlen(n);
}
W static u32 VerFindFileA(u32 how, const char *n, const char *win, const char *app, char *cur, u32 *nc, char *dest, u32 *nd)
{
	char p[300];
	const char *to = how & 1 || !app || !*app ? "C:\\WINDOWS\\SYSTEM" : app;
	(void)win;
	snprintf(p, sizeof p, "%s%s%s", to, to[strlen(to) - 1] == '\\' ? "" : "\\", n ? n : "");
	const char *at = Fattrib(p, 0, 0) >= 0 ? to : "";
	if (cur && nc && *nc) snprintf(cur, *nc, "%s", at);
	if (dest && nd && *nd) snprintf(dest, *nd, "%s", to);
	if (nc) *nc = (u32)strlen(at) + 1;
	if (nd) *nd = (u32)strlen(to) + 1;
	return 0;
}
struct fn version_fns[] = { F(GetFileVersionInfoSizeA), F(GetFileVersionInfoA), F(VerQueryValueA), F(VerLanguageNameA), F(VerFindFileA) };
const int version_n = sizeof version_fns / sizeof *version_fns;

/* ---- mapped files and named memory ------------------------------------------------------------ */
struct mapping { u32 size; u8 *mem; int fd; };          /* the file is read when it is mapped, written back when that ends */
static struct view { u8 *at; u8 *mem; int fd; u32 off, n; } views[64];

W static HANDLE CreateFileMappingA(HANDLE f, void *sa, u32 prot, u32 hi, u32 size, const char *name)
{
	struct handle *p = f == INVALID ? NULL : handle_get(f, H_FILE);
	struct mapping *m;
	(void)sa, (void)hi;
	if (!p && f != INVALID) return 0;
	if (!(m = calloc(1, sizeof *m))) return fail(8);
	m->fd = -1;
	teb->error = 0;
	if (p) {
		long at = Fseek(0, (short)p->fd, 1), end = Fseek(0, (short)p->fd, 2);
		(void)Fseek(at, (short)p->fd, 0);
		m->size = size ? size : (u32)end;
		m->fd = (int)Fdup((short)p->fd);
		m->mem = (prot & 0xFF) == 4 ? (u8 *)1 : NULL;           /* 1: changes go to the file */
		return handle_new(H_MAPPING, 0, m);
	}
	if (name && *name) {
		u32 got[2] = { 0, 0 };
		(void)trap_14_wlll(X_WINSHARE, 0L, (long)name, (long)got);
		if (got[0]) {
			teb->error = 183;                               /* it exists already */
			m->mem = (u8 *)got[0], m->size = got[1];
			return handle_new(H_MAPPING, 0, m);
		}
	}
	m->size = size;
	long at = Mxalloc((long)((size + 4095) & ~4095u), 0x23);        /* everybody's */
	if (at <= 0) { free(m); return fail(8); }
	m->mem = (u8 *)at;
	memset(m->mem, 0, size);
	if (name && *name)
		(void)trap_14_wllll(X_WINSHARE, 1L, (long)name, at, (long)size);
	return handle_new(H_MAPPING, 0, m);
}
W static HANDLE OpenFileMappingA(u32 a, u32 inherit, const char *name)
{
	u32 got[2] = { 0, 0 };
	struct mapping *m;
	(void)a, (void)inherit;
	(void)trap_14_wlll(X_WINSHARE, 0L, (long)name, (long)got);
	if (!got[0]) return fail(2);
	if (!(m = calloc(1, sizeof *m))) return fail(8);
	m->fd = -1, m->mem = (u8 *)got[0], m->size = got[1];
	return handle_new(H_MAPPING, 0, m);
}
W static void *MapViewOfFile(HANDLE h, u32 a, u32 hi, u32 off, u32 n)
{
	struct handle *p = handle_get(h, H_MAPPING);
	(void)hi;
	if (!p) return NULL;
	struct mapping *m = p->p;
	if (!n || off + n > m->size) n = m->size - off;
	if (m->fd < 0)
		return m->mem + off;
	for (int i = 0; i < 64; i++)
		if (!views[i].at) {
			long at = Mxalloc((long)((n + 8191) & ~4095u), 3);
			if (at <= 0) { (void)fail(8); return NULL; }
			(void)Fseek((long)off, (short)m->fd, 0);
			long got = Fread((short)m->fd, (long)n, (void *)at);
			memset((u8 *)at + (got > 0 ? got : 0), 0, ((n + 8191) & ~4095u) - (u32)(got > 0 ? got : 0));
			views[i] = (struct view){ (u8 *)at, (u8 *)at, (a & 2) && m->mem ? (int)Fdup((short)m->fd) : -1, off, n };
			return (void *)at;
		}
	(void)fail(8);
	return NULL;
}
W static void *MapViewOfFileEx(HANDLE h, u32 a, u32 hi, u32 off, u32 n, void *at) { (void)at; return MapViewOfFile(h, a, hi, off, n); }
W static u32 FlushViewOfFile(u8 *at, u32 n)
{
	(void)n;
	for (int i = 0; i < 64; i++)
		if (at && views[i].at == at && views[i].fd >= 0) {
			(void)Fseek((long)views[i].off, (short)views[i].fd, 0);
			(void)Fwrite((short)views[i].fd, (long)views[i].n, at);
		}
	return 1;
}
W static u32 UnmapViewOfFile(u8 *at)
{
	FlushViewOfFile(at, 0);
	for (int i = 0; i < 64; i++)
		if (at && views[i].at == at) {
			if (views[i].fd >= 0) (void)Fclose((short)views[i].fd);
			(void)Mfree(at);
			views[i].at = NULL;
		}
	return 1;
}
void mapping_close(void *p);
void mapping_close(void *p) { struct mapping *m = p; if (m->fd >= 0) (void)Fclose((short)m->fd); free(m); }

/* ---- NTDLL ---------------------------------------------------------------------------------- */
W static u32 NtQueryInformationProcess(HANDLE h, u32 what, u32 *to, u32 n, u32 *got)
{
	(void)h;
	if (what != 7 && what != 0) {
		note("win: NtQueryInformationProcess %u", (unsigned)what);
		return 0xC0000003;                              /* STATUS_INVALID_INFO_CLASS */
	}
	memset(to, 0, n);                                       /* 7: the debugger's port: there is none */
	if (!what && n >= 24) to[1] = (u32)teb->peb, to[4] = teb->pid;
	if (got) *got = n;
	return 0;
}
W static u32 NtQuerySystemInformation(u32 what, void *to, u32 n, u32 *got)
{
	(void)to, (void)n, (void)got;
	note("win: NtQuerySystemInformation %u", (unsigned)what);
	return 0xC0000003;
}
W static u32 IsDebuggerPresent(void) { return 0; }
struct fn ntdll_fns[] = { F(NtQueryInformationProcess), F(NtQuerySystemInformation) };
const int ntdll_n = sizeof ntdll_fns / sizeof *ntdll_fns;

/* ---- memory that doesn't move, atoms ---------------------------------------------------------- */
W static u32 GlobalLock(u32 h) { return h; }
W static u32 GlobalUnlock(u32 h) { (void)h; return 1; }
W static u32 GlobalFlags(u32 h) { (void)h; return 0; }
static char *atoms[256];
static u32 atom(const char *n, int make)
{
	int f = -1;
	if ((u32)n < 65536) return (u32)n;
	for (int i = 0; i < 256; i++) {
		if (atoms[i] && !strcasecmp(atoms[i], n)) return 0xC000u + (u32)i;
		if (!atoms[i] && f < 0) f = i;
	}
	if (!make || f < 0 || !(atoms[f] = strdup(n))) return fail(2);
	return 0xC000u + (u32)f;
}
W u32 GlobalAddAtomA(const char *n);
W u32 GlobalAddAtomA(const char *n) { return atom(n, 1); }
W static u32 GlobalFindAtomA(const char *n) { return atom(n, 0); }
W static u32 GlobalDeleteAtom(u32 a) { (void)a; return 0; }
W static u32 GlobalGetAtomNameA(u32 a, char *to, u32 n)
{
	a = (a & 0xFFFF) - 0xC000;
	if (a > 255 || !atoms[a] || !n) return fail(6);
	snprintf(to, n, "%s", atoms[a]);
	return (u32)strlen(to);
}

struct fn more_fns[] = { F(MapViewOfFileEx), F(GlobalLock), F(GlobalUnlock), { "GlobalHandle", GlobalLock }, { "LocalLock", GlobalLock }, { "LocalUnlock", GlobalUnlock }, F(GlobalFlags),
	F(GlobalAddAtomA), { "AddAtomA", GlobalAddAtomA }, F(GlobalFindAtomA), F(GlobalDeleteAtom), { "DeleteAtom", GlobalDeleteAtom }, F(GlobalGetAtomNameA), F(IsDebuggerPresent), F(CreateFileMappingA), F(OpenFileMappingA), F(MapViewOfFile), F(UnmapViewOfFile), F(FlushViewOfFile) };
const int more_n = sizeof more_fns / sizeof *more_fns;
