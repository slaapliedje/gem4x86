/* Shell links: the COM object with which installers put shortcuts into the start menu. Save writes a .lnk file, by
 * Microsoft's published description of the format (MS-SHLLINK); Load isn't there. */
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "win.h"

#define NOTIMPL 0x80004001u
#define NOIFACE 0x80004002u
struct link {
	const void *const *lnk, *const *file;           /* its two interfaces: IShellLinkA, IPersistFile */
	int refs, icon, show, key;
	char path[260], dir[260], args[260], desc[260], icons[260];
};
/* what a program holds is the address of one of the two */
#define OF_LNK(p) ((struct link *)(p))
#define OF_FILE(p) ((struct link *)(void *)((u32 *)(p) - 1))

static u32 add_ref(struct link *l) { return (u32)++l->refs; }
static u32 release(struct link *l) { u32 n = (u32)--l->refs; if (!n) free(l); return n; }
static u32 query(struct link *l, const u32 *iid, void **to)
{
	*to = NULL;
	if (iid[0] == 0 || iid[0] == 0x000214EE) *to = &l->lnk;         /* IUnknown, IShellLinkA */
	else if (iid[0] == 0x0000010B || iid[0] == 0x0000010C) *to = &l->file;  /* IPersistFile, IPersist */
	else return NOIFACE;
	add_ref(l);
	return 0;
}

W static u32 l_query(void *p, const u32 *iid, void **to) { return query(OF_LNK(p), iid, to); }
W static u32 l_add(void *p) { return add_ref(OF_LNK(p)); }
W static u32 l_release(void *p) { return release(OF_LNK(p)); }
static u32 get(const char *s, char *to, int n) { if (n > 0) strncpy(to, s, (size_t)n), to[n - 1] = 0; return 0; }
static u32 set(char *to, const char *s) { strncpy(to, s ? s : "", 259); return 0; }
W static u32 GetPath(void *p, char *to, int n, void *found, u32 f) { (void)found, (void)f; return get(OF_LNK(p)->path, to, n); }
W static u32 GetIDList(void *p, u32 *to) { (void)p; *to = 0; return 1; }
W static u32 SetIDList(void *p, u32 a) { (void)p, (void)a; return 0; }
W static u32 GetDescription(void *p, char *to, int n) { return get(OF_LNK(p)->desc, to, n); }
W static u32 SetDescription(void *p, const char *s) { return set(OF_LNK(p)->desc, s); }
W static u32 GetWorkingDirectory(void *p, char *to, int n) { return get(OF_LNK(p)->dir, to, n); }
W static u32 SetWorkingDirectory(void *p, const char *s) { return set(OF_LNK(p)->dir, s); }
W static u32 GetArguments(void *p, char *to, int n) { return get(OF_LNK(p)->args, to, n); }
W static u32 SetArguments(void *p, const char *s) { return set(OF_LNK(p)->args, s); }
W static u32 GetHotkey(void *p, u16 *to) { *to = (u16)OF_LNK(p)->key; return 0; }
W static u32 SetHotkey(void *p, u32 k) { OF_LNK(p)->key = (int)(k & 0xFFFF); return 0; }
W static u32 GetShowCmd(void *p, int *to) { *to = OF_LNK(p)->show; return 0; }
W static u32 SetShowCmd(void *p, int n) { OF_LNK(p)->show = n; return 0; }
W static u32 GetIconLocation(void *p, char *to, int n, int *i) { *i = OF_LNK(p)->icon; return get(OF_LNK(p)->icons, to, n); }
W static u32 SetIconLocation(void *p, const char *s, int i) { OF_LNK(p)->icon = i; return set(OF_LNK(p)->icons, s); }
W static u32 SetRelativePath(void *p, const char *s, u32 z) { (void)p, (void)s, (void)z; return 0; }
W static u32 Resolve(void *p, u32 w, u32 f) { (void)p, (void)w, (void)f; return 0; }
W static u32 SetPath(void *p, const char *s) { return set(OF_LNK(p)->path, s); }

W static u32 f_query(void *p, const u32 *iid, void **to) { return query(OF_FILE(p), iid, to); }
W static u32 f_add(void *p) { return add_ref(OF_FILE(p)); }
W static u32 f_release(void *p) { return release(OF_FILE(p)); }
static const u32 clsid[4] = { 0x00021401, 0, 0x000000C0, 0x46000000 };
W static u32 GetClassID(void *p, u32 *to) { (void)p; memcpy(to, clsid, 16); return 0; }
W static u32 IsDirty(void *p) { (void)p; return 1; }
W static u32 Load(void *p, const u16 *n, u32 mode) { (void)p, (void)n, (void)mode; return NOTIMPL; }
W static u32 SaveCompleted(void *p, const u16 *n) { (void)p, (void)n; return 0; }
W static u32 GetCurFile(void *p, u16 **to) { (void)p; *to = NULL; return 1; }

static u8 *text(u8 *o, const char *s)           /* its length, and itself */
{
	size_t n = strlen(s);
	*o++ = (u8)n, *o++ = (u8)(n >> 8);
	memcpy(o, s, n);
	return o + n;
}
W static u32 Save(void *p, const u16 *name, u32 keep)
{
	struct link *l = OF_FILE(p);
	char n[260];
	int i = 0;
	(void)keep;
	if (!name) return 0x80070057;
	for (; name[i] && i < 259; i++) n[i] = (char)name[i];
	n[i] = 0;
	for (i = 3; n[i]; i++)                          /* its folders */
		if (n[i] == '\\') {
			n[i] = 0;
			(void)Dcreate(n);
			n[i] = '\\';
		}
	u8 *b = calloc(1, 2048), *o = b;
	if (!b) return 0x8007000E;
	u32 *h = (u32 *)(void *)b, k = (u32)strlen(l->path), *inf;
	h[0] = 76;
	memcpy(h + 1, clsid, 16);
	h[5] = (k ? 2u : 0) | (l->desc[0] ? 4u : 0) | (l->dir[0] ? 0x10u : 0) | (l->args[0] ? 0x20u : 0) | (l->icons[0] ? 0x40u : 0);
	h[14] = (u32)l->icon, h[15] = l->show ? (u32)l->show : 1, h[16] = (u32)l->key;
	o += 76;
	if (k) {                                        /* where the program is: on a fixed disk, this path */
		u32 q[] = { 28 + 17 + k + 2, 28, 1, 28, 28 + 17, 0, 28 + 17 + k + 1, 17, 3, 0, 16 };
		inf = q;
		memcpy(o, inf, sizeof q);
		memcpy(o + 28 + 17, l->path, k);
		o += q[0];
	}
	if (l->desc[0]) o = text(o, l->desc);
	if (l->dir[0]) o = text(o, l->dir);
	if (l->args[0]) o = text(o, l->args);
	if (l->icons[0]) o = text(o, l->icons);
	o += 4;                                         /* no more blocks */
	long fd = Fcreate(n, 0), r = fd < 0 ? fd : Fwrite((short)fd, o - b, b);
	if (fd >= 0) (void)Fclose((short)fd);
	free(b);
	return r == o - b ? 0 : 0x80030005;
}

static const void *const v_link[] = { l_query, l_add, l_release, GetPath, GetIDList, SetIDList, GetDescription, SetDescription, GetWorkingDirectory, SetWorkingDirectory, GetArguments, SetArguments,
	GetHotkey, SetHotkey, GetShowCmd, SetShowCmd, GetIconLocation, SetIconLocation, SetRelativePath, Resolve, SetPath };
static const void *const v_file[] = { f_query, f_add, f_release, GetClassID, IsDirty, Load, Save, SaveCompleted, GetCurFile };

u32 dx_class(const void *id, void **to);          /* dx.c */
W u32 CoCreateInstance(const u32 *cls, void *outer, u32 how, const u32 *iid, void **to);
W u32 CoCreateInstance(const u32 *cls, void *outer, u32 how, const u32 *iid, void **to)
{
	if (dx_class(cls, to)) return 0;
	(void)how;
	*to = NULL;
	if (outer || memcmp(cls, clsid, 16)) {
		note("win: no COM class %08x", (unsigned)cls[0]);
		return 0x80040154;
	}
	struct link *l = calloc(1, sizeof *l);
	if (!l) return 0x8007000E;
	l->lnk = v_link, l->file = v_file;
	l->refs = 1;
	u32 r = query(l, iid, to);
	release(l);
	return r;
}

/* DSETUP.DLL, DirectX's own installer, which games call after theirs: what there is of DirectX here is built in, and
 * nothing is to be installed over it. (A real one on the CD isn't loaded: ours come first.) */
W static u32 DirectXSetupA(HANDLE w, const char *from, u32 flags) { (void)w, (void)from, (void)flags; return 0; }
W static u32 DirectXSetupSetCallback(u32 fn) { (void)fn; return 0; }
W static u32 DirectXSetupGetVersion(u32 *v, u32 *rev) { if (v) *v = 0x00040007; if (rev) *rev = 700; return 1; }
struct fn dsetup_fns[] = { { "DirectXSetupA", DirectXSetupA }, { "DirectXSetupSetCallback", DirectXSetupSetCallback }, { "DirectXSetupGetVersion", DirectXSetupGetVersion } };
