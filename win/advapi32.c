/* ADVAPI32: the registry, a text file (C:\WINDOWS\REGISTRY.TXT), read when it is first asked for and written when a key is
 * closed after a change. And the odds and ends of SHELL32, OLE32, WINMM, COMCTL32, COMDLG32 that programs ask for. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include "win.h"

struct val { struct val *next; char *name; u32 type, size; u8 *data; };
struct key { struct key *next, *sub, *up; char *name; struct val *vals; };
static struct key root;                         /* its keys are HKEY_CLASSES_ROOT and so on */
static int loaded, changed;
#define FILE_ "C:\\WINDOWS\\REGISTRY.TXT"
static const char *const tops[7] = { "HKEY_CLASSES_ROOT", "HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE", "HKEY_USERS", "HKEY_PERFORMANCE_DATA", "HKEY_CURRENT_CONFIG", "HKEY_DYN_DATA" };

static struct key *sub_key(struct key *k, const char *path, int make)
{
	while (k && path && *path) {
		size_t n = strcspn(path, "\\");
		struct key **e = &k->sub, *s;
		for (; (s = *e); e = &s->next)
			if (strlen(s->name) == n && !strncasecmp(s->name, path, n))
				break;
		if (!s && n) {
			if (!make || !(s = calloc(1, sizeof *s)))
				return NULL;
			s->name = calloc(1, n + 1);
			memcpy(s->name, path, n);
			s->up = k;
			*e = s;
		}
		if (n) k = s;
		path += n + (path[n] == '\\');
	}
	return k;
}
static struct val *value(struct key *k, const char *name, int make)
{
	struct val **e = &k->vals;
	if (!name) name = "";
	for (; *e; e = &(*e)->next)
		if (!strcasecmp((*e)->name, name))
			return *e;
	if (make && (*e = calloc(1, sizeof **e)))
		(*e)->name = strdup(name);
	return *e;
}
static void set_value(struct key *k, const char *name, u32 type, const void *data, u32 size)
{
	struct val *v = value(k, name, 1);
	u8 *d = malloc(size + 2);
	if (!v || !d) return;
	memcpy(d, data, size);
	d[size] = d[size + 1] = 0;
	free(v->data);
	v->data = d, v->size = size, v->type = type;
}
static int hex(int c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }
static void load(void)
{
	static char l[8192];
	struct key *k = &root;
	loaded = 1;
	for (int i = 0; i < 7; i++)
		(void)sub_key(&root, tops[i], 1);
	FILE *f = fopen(FILE_, "rb");
	while (f && fgets(l, sizeof l, f)) {
		l[strcspn(l, "\r\n")] = 0;
		if (l[0] == '[') {
			l[strlen(l) - 1] = 0;
			k = sub_key(&root, l + 1, 1);
		} else if (k && l[0]) {         /* type:name=hex digits */
			char *n = strchr(l, ':'), *d = strrchr(l, '=');
			if (!n || !d || d < n) continue;
			*d++ = 0;
			u32 s = (u32)strlen(d) / 2;
			for (u32 i = 0; i < s; i++)
				d[i] = (char)(hex(d[2 * i]) << 4 | hex(d[2 * i + 1]));
			set_value(k, n + 1, (u32)atoi(l), d, s);
		}
	}
	if (f) fclose(f);
	k = sub_key(&root, "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion", 1);
	/* Where there is room, but C: once something was installed there */
	struct val *v = k ? value(k, "ProgramFilesDir", 0) : NULL;
	if (k && (!v || (v->size == 17 && !memcmp(v->data, "C:\\Program Files", 17))) && Fattrib("C:\\Program Files", 0, 0) < 0) {
		char d[] = "C:\\Program Files";
		d[0] = roomy_drive();
		set_value(k, "ProgramFilesDir", 1, d, 17);
	}
}
static void save_key(FILE *f, struct key *k, char *path)
{
	size_t n = strlen(path);
	for (struct key *s = k->sub; s; s = s->next) {
		sprintf(path + n, "%s%s", n ? "\\" : "", s->name);
		if (s->vals || !s->sub)
			fprintf(f, "[%s]\r\n", path);
		for (struct val *v = s->vals; v; v = v->next) {
			fprintf(f, "%u:%s=", (unsigned)v->type, v->name);
			for (u32 i = 0; i < v->size; i++)
				fprintf(f, "%02x", v->data[i]);
			fprintf(f, "\r\n");
		}
		save_key(f, s, path);
		path[n] = 0;
	}
}
void reg_save(void);
void reg_save(void)
{
	static char path[1024];
	if (!changed) return;
	changed = 0;
	(void)Dcreate("C:\\WINDOWS");
	FILE *f = fopen(FILE_, "wb");
	if (!f) return;
	path[0] = 0;
	save_key(f, &root, path);
	fclose(f);
}

static struct key *key_of(HANDLE h)
{
	if (!loaded) load();
	if (h >> 31 && (h & 0x7FFFFFFF) < 7)
		return sub_key(&root, tops[h & 7], 1);
	struct handle *p = handle_get(h, H_KEY);
	return p ? p->p : NULL;
}
long reg_text(const char *path, const char *name, char *to, u32 room, const char *set)
{
	if (!loaded) load();
	struct key *k = sub_key(sub_key(&root, tops[2], 1), path, set != NULL);
	struct val *v;
	if (!k) return -1;
	if (set) {
		if (name) set_value(k, name, 1, set, (u32)strlen(set) + 1);
		else k->vals = NULL;                    /* the service is gone */
		changed = 1;
		reg_save();
		return 0;
	}
	if (!(v = value(k, name, 0))) return -1;
	snprintf(to, room, "%s", (const char *)v->data);
	return 0;
}
static u32 open_key(HANDLE h, const char *path, int make, HANDLE *to, u32 *how)
{
	struct key *k = key_of(h), *s;
	if (!k) return 6;
	s = sub_key(k, path, 0);
	if (how) *how = s ? 2 : 1;
	if (!s) {
		if (!make) return 2;
		s = sub_key(k, path, 1);
		changed = 1;
	}
	return s && (*to = handle_new(H_KEY, 0, s)) ? 0 : 8;
}
W static u32 RegOpenKeyA(HANDLE h, const char *p, HANDLE *to) { return open_key(h, p, 0, to, NULL); }
W static u32 RegOpenKeyExA(HANDLE h, const char *p, u32 o, u32 a, HANDLE *to) { (void)o, (void)a; return open_key(h, p, 0, to, NULL); }
W static u32 RegEnumKeyExA(HANDLE h, u32 i, char *n, u32 *size, u32 *r, char *c, u32 *cs, u64 *t)
{
	struct key *k = key_of(h);
	(void)r, (void)c, (void)cs;
	if (!k) return 6;
	for (k = k->sub; k && i; k = k->next) i--;
	if (!k) return 259;
	if (strlen(k->name) >= *size) return 234;
	*size = (u32)strlen(strcpy(n, k->name));
	if (t) *t = 0;
	return 0;
}
W static u32 RegCreateKeyA(HANDLE h, const char *p, HANDLE *to) { return open_key(h, p, 1, to, NULL); }
W static u32 RegCreateKeyExA(HANDLE h, const char *p, u32 r, char *c, u32 o, u32 a, void *s, HANDLE *to, u32 *how) { (void)r, (void)c, (void)o, (void)a, (void)s; return open_key(h, p, 1, to, how); }
W static u32 RegCloseKey(HANDLE h)
{
	struct handle *p;
	reg_save();
	if (h >> 31) return 0;
	if (!(p = handle_get(h, H_KEY))) return 6;
	p->kind = H_FREE;
	return 0;
}
W static u32 RegSetValueExA(HANDLE h, const char *n, u32 r, u32 type, const void *d, u32 size)
{
	(void)r;
	struct key *k = key_of(h);
	if (!k) return 6;
	set_value(k, n, type, d, size);
	changed = 1;
	return 0;
}
W static u32 RegQueryValueExA(HANDLE h, const char *n, u32 *r, u32 *type, void *d, u32 *size)
{
	(void)r;
	struct key *k = key_of(h);
	struct val *v = k ? value(k, n, 0) : NULL;
	if (!k) return 6;
	if (!v) return 2;
	if (type) *type = v->type;
	if (d && size && *size < v->size) {
		*size = v->size;
		return 234;
	}
	if (d) memcpy(d, v->data, v->size);
	if (size) *size = v->size;
	return 0;
}
W static u32 RegDeleteValueA(HANDLE h, const char *n)
{
	struct key *k = key_of(h);
	if (!k) return 6;
	for (struct val **e = &k->vals; *e; e = &(*e)->next)
		if (!strcasecmp((*e)->name, n ? n : "")) {
			struct val *v = *e;
			*e = v->next;
			free(v->name), free(v->data), free(v);
			changed = 1;
			return 0;
		}
	return 2;
}
static void drop_key(struct key *k)
{
	while (k->sub) {
		struct key *s = k->sub;
		k->sub = s->next;
		drop_key(s);
	}
	while (k->vals) {
		struct val *v = k->vals;
		k->vals = v->next;
		free(v->name), free(v->data), free(v);
	}
	free(k->name);
	free(k);
}
W static u32 RegDeleteKeyA(HANDLE h, const char *n)
{
	struct key *k = key_of(h), *s = k ? sub_key(k, n, 0) : NULL;
	if (!s || s == k) return 2;
	for (struct key **e = &s->up->sub; *e; e = &(*e)->next)
		if (*e == s) {
			*e = s->next;
			drop_key(s);
			changed = 1;
			return 0;
		}
	return 2;
}
/* the same with 16-bit characters; what a value holds becomes bytes in the file, and is wide again when it is read */
static char *thin(const u16 *w, char *to, int room)
{
	int i = 0;
	if (!w) return NULL;
	for (; w[i] && i < room - 1; i++) to[i] = (char)(w[i] < 256 ? w[i] : '?');
	to[i] = 0;
	return to;
}
W static u32 RegCreateKeyExW(HANDLE h, const u16 *p, u32 r, u16 *c, u32 o, u32 a, void *s, HANDLE *to, u32 *how) { char t[300]; (void)r, (void)c, (void)o, (void)a, (void)s; return open_key(h, thin(p, t, sizeof t), 1, to, how); }
W static u32 RegOpenKeyExW(HANDLE h, const u16 *p, u32 o, u32 a, HANDLE *to) { char t[300]; (void)o, (void)a; return open_key(h, thin(p, t, sizeof t), 0, to, NULL); }
W static u32 RegSetValueExW(HANDLE h, const u16 *n, u32 r, u32 type, const void *d, u32 size)
{
	char t[200], v[600];
	if (type != 1 && type != 2) return RegSetValueExA(h, thin(n, t, sizeof t), r, type, d, size);
	(void)thin(d, v, sizeof v);
	return RegSetValueExA(h, thin(n, t, sizeof t), r, type, v, (u32)strlen(v) + 1);
}
W static u32 RegQueryValueExW(HANDLE h, const u16 *n, u32 *r, u32 *type, void *d, u32 *size)
{
	char t[200], v[600];
	u32 ty = 0, k = sizeof v, e = RegQueryValueExA(h, thin(n, t, sizeof t), r, &ty, v, &k);
	if (e) return e;
	if (type) *type = ty;
	int s = ty == 1 || ty == 2;
	u32 need = s ? k * 2 : k, room = size ? *size : 0;
	if (size) *size = need;
	if (!d) return 0;
	if (room < need) return 234;
	if (s) for (u32 i = 0; i < k; i++) ((u16 *)d)[i] = (u8)v[i];
	else memcpy(d, v, k);
	return 0;
}
W static u32 RegQueryInfoKeyA(HANDLE h, char *cl, u32 *ncl, u32 *r, u32 *subs, u32 *maxsub, u32 *maxcl, u32 *vals, u32 *maxname, u32 *maxval, u32 *sec, u32 *t)
{
	(void)cl, (void)r, (void)maxcl, (void)sec;
	struct key *k = key_of(h);
	u32 n = 0, m = 0, v = 0, mn = 0, mv = 0;
	if (!k) return 6;
	for (struct key *s = k->sub; s; s = s->next, n++) if (strlen(s->name) > m) m = (u32)strlen(s->name);
	for (struct val *x = k->vals; x; x = x->next, v++) {
		if (strlen(x->name) > mn) mn = (u32)strlen(x->name);
		if (x->size > mv) mv = x->size;
	}
	if (ncl) *ncl = 0;
	if (subs) *subs = n;
	if (maxsub) *maxsub = m;
	if (vals) *vals = v;
	if (maxname) *maxname = mn;
	if (maxval) *maxval = mv;
	if (t) t[0] = t[1] = 0;
	return 0;
}
W static u32 GetUserNameA(char *to, u32 *n)
{
	if (*n < 5) return *n = 5, fail(122);
	strcpy(to, "User");
	*n = 5;
	return 1;
}
W static u32 no3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return fail(120); }
W static u32 no6(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { (void)a, (void)b, (void)c, (void)d, (void)e, (void)f; return fail(120); }

#define F(n) { #n, n }
W static u32 RegQueryValueA(HANDLE h, const char *sub, char *to, s32 *size)       /* a key's own value */
{
	HANDLE k = h;
	u32 type, r;
	if (sub && *sub && (r = RegOpenKeyExA(h, sub, 0, 0x20019, &k)) != 0) return r;
	r = RegQueryValueExA(k, NULL, NULL, &type, to, (u32 *)size);
	if (r == 2 && size) { if (to && *size) *to = 0; *size = 1; r = 0; }
	if (k != h) RegCloseKey(k);
	return r;
}
W static u32 RegEnumKeyA(HANDLE h, u32 i, char *n, u32 room) { u32 s = room; return RegEnumKeyExA(h, i, n, &s, NULL, NULL, NULL, NULL); }
W static u32 RegEnumValueA(HANDLE h, u32 i, char *n, u32 *room, u32 *r, u32 *type, u8 *d, u32 *size)
{
	struct key *k = key_of(h);
	(void)r;
	if (!k) return 6;
	struct val *v = k->vals;
	while (v && i) v = v->next, i--;
	if (!v) return 259;
	if (strlen(v->name) >= *room) return 234;
	*room = (u32)strlen(strcpy(n, v->name));
	if (type) *type = v->type;
	if (size) {
		if (d && *size < v->size) { *size = v->size; return 234; }
		if (d) memcpy(d, v->data, v->size);
		*size = v->size;
	}
	return 0;
}
W static u32 RegConnectRegistryA(const char *m, HANDLE h, HANDLE *to) { if (m && *m) return 53; *to = h; return 0; }
/* Who is who, of Windows NT: Windows 98 has none of it either */
W static u32 nt1(u32 a) { (void)a; return 0; }
W static u32 nt2(u32 a, u32 b) { (void)a, (void)b; return fail(120); }
W static u32 nt3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return fail(120); }
W static u32 nt4(u32 a, u32 b, u32 c, u32 d) { (void)a, (void)b, (void)c, (void)d; return fail(120); }
W static u32 nt5(u32 a, u32 b, u32 c, u32 d, u32 e) { (void)a, (void)b, (void)c, (void)d, (void)e; return fail(120); }
W static u32 nt11(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j, u32 k) { (void)a, (void)b, (void)c, (void)d, (void)e, (void)f, (void)g, (void)h, (void)i, (void)j, (void)k; return fail(120); }
struct fn advapi32_fns[] = {
	F(RegEnumKeyA), F(RegEnumValueA), F(RegConnectRegistryA), { "FreeSid", nt1 }, { "EqualSid", nt2 }, { "SetSecurityDescriptorOwner", nt3 }, { "OpenThreadToken", nt4 }, { "GetTokenInformation", nt5 }, { "AllocateAndInitializeSid", nt11 },
	F(RegQueryValueA),
	F(RegOpenKeyA), F(RegOpenKeyExA), F(RegCreateKeyExW), F(RegOpenKeyExW), F(RegSetValueExW), F(RegQueryValueExW), F(RegEnumKeyExA), F(RegCreateKeyA), F(RegCreateKeyExA), F(RegCloseKey), F(RegSetValueExA), F(RegQueryValueExA), F(RegDeleteValueA), F(RegDeleteKeyA),
	F(RegQueryInfoKeyA), F(GetUserNameA), { "OpenProcessToken", no3 }, { "LookupPrivilegeValueA", no3 }, { "AdjustTokenPrivileges", no6 },
};
const int advapi32_n = sizeof advapi32_fns / sizeof *advapi32_fns;

/* ---- the others -------------------------------------------------------------------------------------- */

W static u32 timeGetTime(void) { return ticks(); }
W u32 timeSetEvent(u32 ms, u32 res, u32 fn, u32 user, u32 how);  /* threads.c */
W u32 timeKillEvent(u32 id);
W static u32 mm0(void) { return 0; }                    /* no joysticks, no mixers */
W static u32 mm1(u32 a) { (void)a; return 0; }
W static u32 bad2(u32 a, u32 b) { (void)a, (void)b; return 6; }         /* MMSYSERR_NODRIVER */
W static u32 bad3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return 6; }
W static u32 mci4(u32 a, u32 b, u32 c, u32 d) { (void)a, (void)b, (void)c, (void)d; return 266; }       /* MCIERR_CANNOT_LOAD_DRIVER */
/* Little sounds of buttons: not yet */
W static u32 PlaySoundA(const char *n, u32 inst, u32 how) { (void)n, (void)inst, (void)how; return 0; }
W static u32 sndPlaySoundA(const char *n, u32 how) { (void)n, (void)how; return 0; }
W static u32 mciGetErrorStringA(u32 e, char *to, u32 n) { snprintf(to, n, "MCI error %u", (unsigned)e); return 1; }
W static u32 waveOutGetID(u32 h, u32 *id) { (void)h; *id = 0; return 0; }
struct fn winmm_fns[] = { F(mciGetErrorStringA), F(waveOutGetID), F(sndPlaySoundA), F(PlaySoundA), { "midiOutGetNumDevs", mm0 }, F(timeGetTime), { "timeBeginPeriod", mm1 }, F(timeSetEvent), F(timeKillEvent), { "timeEndPeriod", mm1 }, { "joyGetNumDevs", mm0 }, { "joyGetPosEx", bad2 }, { "joyGetDevCapsA", bad3 },
	{ "mixerGetNumDevs", mm0 }, { "auxGetNumDevs", mm0 }, { "auxSetVolume", bad2 }, { "auxGetDevCapsA", bad3 }, { "mciSendCommandA", mci4 }, { "mixerGetDevCapsA", bad3 },
	{ "mixerGetLineInfoA", bad3 }, { "mixerSetControlDetails", bad3 }, { "mixerGetControlDetailsA", bad3 }, };

W static u32 zero0(void) { return 0; }
W static u32 one1(u32 a) { (void)a; return 1; }
W static u32 ok1(u32 a) { (void)a; return 0; }
W u32 CoCreateInstance(const u32 *cls, void *outer, u32 how, const u32 *iid, void **to);      /* shlink.c */
W static u32 CoCreateGuid(u32 *g)
{
	static u32 n;
	g[0] = ticks() * 2654435761u, g[1] = 0x40000000 | (++n * 40503 & 0xFFF), g[2] = 0x80 | teb->pid << 16, g[3] = n ^ ticks();
	return 0;
}
W static u32 StringFromGUID2(const u8 *g, u16 *to, int room)
{
	char t[40];
	if (room < 39) return 0;
	sprintf(t, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned)*(const u32 *)(const void *)g, *(const u16 *)(const void *)(g + 4), *(const u16 *)(const void *)(g + 6),
		g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
	for (int i = 0; i < 39; i++) to[i] = (u8)t[i];
	return 39;
}
struct fn ole32_fns[] = { F(StringFromGUID2), { "OleInitialize", ok1 }, { "OleUninitialize", zero0 }, F(CoCreateInstance), F(CoCreateGuid), { "CoInitialize", ok1 }, { "CoUninitialize", zero0 } };

/* A folder's number stands for its list of identifiers */
W static u32 SHGetSpecialFolderLocation(HANDLE w, int id, u32 *pidl) { (void)w; *pidl = 0x10000u + (u32)id; return 0; }
W static u32 SHGetPathFromIDListA(u32 pidl, char *to)
{
	const char *s = "C:\\WINDOWS";
	switch (pidl - 0x10000) {
	case 0: case 16: case 25: s = "C:\\WINDOWS\\Desktop"; break;
	case 2: case 23: s = "C:\\WINDOWS\\Start Menu\\Programs"; break;
	case 5: s = "C:\\My Documents"; break;
	case 11: case 22: s = "C:\\WINDOWS\\Start Menu"; break;
	}
	strcpy(to, s);
	return 1;
}
/* Programs are started. For documents and web addresses nobody is there yet (31: no program belongs to it). */
W static u32 ShellExecuteA(HANDLE w, const char *op, const char *f, const char *a, const char *d, int show)
{
	(void)w, (void)show;
	note("win: ShellExecute %s", f ? f : "");
	if (!f || (op && strcasecmp(op, "open"))) return 31;
	const char *dot = strrchr(f, '.');
	if (!dot || strchr(dot, '\\') || strcasecmp(dot, ".exe")) return 31;
	return run_program(f, a, d && *d ? d : NULL, NULL) ? 33 : 2;
}
W static u32 Shell_NotifyIconA(u32 op, void *d) { (void)op, (void)d; return 1; }
W static u32 ShellExecuteExA(u32 *x)            /* SHELLEXECUTEINFO */
{
	const char *verb = (const char *)x[3], *f = (const char *)x[4];
	u32 p = 0;
	const char *dot = f ? strrchr(f, '.') : NULL;
	note("win: ShellExecuteEx %s %s", f ? f : "", x[5] ? (const char *)x[5] : "");
	if (!f || (verb && *verb && strcasecmp(verb, "open")) || !dot || strcasecmp(dot, ".exe")) return x[8] = 31, fail(1155);
	if (!run_program(f, (const char *)x[5], x[6] ? (const char *)x[6] : NULL, x[1] & 0x40 ? &p : NULL)) return x[8] = 2, fail(2);
	x[8] = 33;
	if (x[1] & 0x40) x[14] = p;
	return 1;
}
W static u32 SHGetMalloc(u32 *p) { *p = 0; return 0x80004005; }
W static void SHChangeNotify(u32 a, u32 b, u32 c, u32 d) { (void)a, (void)b, (void)c, (void)d; }
W static u32 SHAppBarMessage(u32 m, void *d) { (void)m, (void)d; return 0; }   /* there is no bar with tasks */
struct fn shell32_fns[] = { F(SHAppBarMessage), F(ShellExecuteExA), F(SHGetMalloc), F(SHChangeNotify), F(SHGetSpecialFolderLocation), F(SHGetPathFromIDListA), F(ShellExecuteA), F(Shell_NotifyIconA) };
struct fn comctl32_fns[] = { { "#17", zero0 }, { "InitCommonControls", zero0 }, { "InitCommonControlsEx", one1 } };
/* IMM32: typing Chinese, Japanese and Korean, which there is not: no window has a context for it */
W static u32 ImmAssociateContext(u32 w, u32 c) { (void)w, (void)c; return 0; }
W static u32 ImmGetContext(u32 w) { (void)w; return 0; }
W static u32 ImmReleaseContext(u32 w, u32 c) { (void)w, (void)c; return 1; }
W static u32 ImmGetOpenStatus(u32 c) { (void)c; return 0; }
struct fn imm32_fns[4] = { F(ImmAssociateContext), F(ImmGetContext), F(ImmReleaseContext), F(ImmGetOpenStatus) };
W u32 GetOpenFileNameA(u8 *o);
W u32 GetSaveFileNameA(u8 *o);
/* OLEAUT32: LoadTypeLib and RegisterTypeLib, by number: there are none */
W static u32 no_typelib2(u32 a, u32 b) { (void)a, (void)b; return 0x80029C4A; }
W static u32 no_typelib3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return 0x80029C4A; }
W static u32 EnumPortsA(void *n, u32 l, void *b, u32 cb, u32 *need, u32 *got) { (void)n, (void)l, (void)b, (void)cb; if (need) *need = 0; if (got) *got = 0; return 1; }
struct fn winspool_fns[1] = { F(EnumPortsA) };
struct fn oleaut32_fns[2] = { { "#161", no_typelib2 }, { "#163", no_typelib3 } };
struct fn comdlg32_fns[] = { F(GetOpenFileNameA), F(GetSaveFileNameA), { "CommDlgExtendedError", zero0 }, { "ChooseColorA", ok1 } };
const int others_n[5] = { sizeof winmm_fns / sizeof *winmm_fns, sizeof ole32_fns / sizeof *ole32_fns, sizeof shell32_fns / sizeof *shell32_fns,
	sizeof comctl32_fns / sizeof *comctl32_fns, sizeof comdlg32_fns / sizeof *comdlg32_fns };
