/* Drivers of Windows NT, and the services that install them. A driver runs here as a part of the program that opens it, in
 * ring 3 like the rest of it: it is loaded like a DLL, against a small NTOSKRNL.EXE, and asked with I/O requests as the
 * real one builds them. What it may not do itself (the debug registers) is answered in runwin.c. The structures are those
 * of Microsoft's driver kit, by their offsets. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "win.h"
#define F(n) { #n, n }
#define SERVICES "SYSTEM\\CurrentControlSet\\Services\\"

long reg_text(const char *path, const char *name, char *to, u32 room, const char *set);        /* advapi32.c */

struct ustr { u16 len, room; u16 *s; };
struct driver { struct driver *next; char name[40]; struct module *m; u32 obj[42]; };        /* obj: DRIVER_OBJECT */
static struct driver *drivers;
static char links[8][2][64];                            /* \DosDevices\X, \Device\X */

static u32 r32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static void text(const struct ustr *u, char *to)
{
	int n = 0;
	for (; u && u->s && n < u->len / 2 && n < 63; n++) to[n] = (char)u->s[n];
	to[n] = 0;
}
static u16 *wide(const char *s)
{
	u16 *w = calloc(strlen(s) + 1, 2);
	for (int i = 0; w && s[i]; i++) w[i] = (u8)s[i];
	return w;
}

/* ---- what NTOSKRNL.EXE has ------------------------------------------------------------------- */
W static void RtlInitUnicodeString(struct ustr *u, u16 *s)
{
	u32 n = 0;
	while (s && s[n]) n++;
	u->s = s, u->len = (u16)(2 * n), u->room = (u16)(s ? 2 * n + 2 : 0);
}
W static u32 RtlEqualUnicodeString(const struct ustr *a, const struct ustr *b, u32 anycase)
{
	if (a->len != b->len) return 0;
	for (int i = 0; i < a->len / 2; i++) {
		u32 x = a->s[i], y = b->s[i];
		if ((anycase & 255) && x - 'a' < 26) x -= 32;
		if ((anycase & 255) && y - 'a' < 26) y -= 32;
		if (x != y) return 0;
	}
	return 1;
}
W static u32 IoCreateDevice(u32 *drv, u32 ext, const struct ustr *name, u32 type, u32 chars, u32 excl, u32 **to)
{
	char n[64];
	u32 *d = calloc(1, 0xB8 + ext);
	(void)excl;
	if (!d) return 0xC000009A;
	text(name, n);
	note("win: a driver's device %s", n);
	((u16 *)d)[0] = 3, ((u16 *)d)[1] = (u16)(0xB8 + ext);
	d[1] = 1, d[2] = (u32)drv, d[3] = drv[1];
	d[7] = 0x80, d[8] = chars, d[10] = ext ? (u32)d + 0xB8 : 0, d[11] = type;       /* 0x80: not ready yet */
	((u8 *)d)[0x30] = 1;
	drv[1] = (u32)d;
	*to = d;
	return 0;
}
W static void IoDeleteDevice(u32 *d) { u32 *drv = (u32 *)d[2]; if (drv[1] == (u32)d) drv[1] = d[3]; free(d); }
W static u32 IoCreateSymbolicLink(const struct ustr *l, const struct ustr *d)
{
	for (int i = 0; i < 8; i++)
		if (!links[i][0][0]) {
			text(l, links[i][0]), text(d, links[i][1]);
			note("win: %s is %s", links[i][0], links[i][1]);
			return 0;
		}
	return 0xC000009A;
}
W static u32 IoDeleteSymbolicLink(const struct ustr *l)
{
	char n[64];
	text(l, n);
	for (int i = 0; i < 8; i++)
		if (!strcasecmp(links[i][0], n)) { links[i][0][0] = 0; return 0; }
	return 0xC0000034;
}
__attribute__((fastcall)) static void IofCompleteRequest(u32 *irp, u32 boost) { (void)irp, (void)boost; }
/* What every Windows 2000 has in there */
static void nt_registry(void)
{
	static const char *const v[][2] = { { "CurrentVersion", "5.0" }, { "CurrentBuildNumber", "2195" }, { "CurrentType", "Uniprocessor Free" },
		{ "CSDVersion", "Service Pack 4" }, { "ProductName", "Microsoft Windows 2000" }, { "SystemRoot", "C:\\WINDOWS" } };
	char t[8];
	const char *k = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
	if (reg_text(k, v[0][0], t, sizeof t, NULL) >= 0) return;
	for (u32 n = 0; n < sizeof v / sizeof *v; n++)
		(void)reg_text(k, v[n][0], NULL, 0, v[n][1]);
}
/* A table of names: each value goes to a routine, or straight to where the entry says (flag 20h) */
struct query { u32 routine, flags; const u16 *name; void *to; u32 type; const void *dflt; u32 n; };
W static u32 RtlQueryRegistryValues(u32 rel, const u16 *path, struct query *q, void *ctx, void *env)
{
	static const char *const roots[] = { "", "SYSTEM\\CurrentControlSet\\Services\\", "SYSTEM\\CurrentControlSet\\Control\\", "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\", "HARDWARE\\DeviceMap\\" };
	char key[200], name[80], val[264], *p = key;
	int n = 0;
	(void)env;
	nt_registry();
	n = snprintf(key, sizeof key, "%s", roots[(rel & 0xFFFF) < 5 ? rel & 0xFFFF : 0]);
	for (; path && *path && n < 198; path++) key[n++] = (char)*path;
	key[n] = 0;
	if (!strncasecmp(p, "\\Registry\\Machine\\", 18)) p += 18;
	for (; q->routine || q->name; q++) {
		int k = 0;
		for (; q->name && q->name[k] && k < 79; k++) name[k] = (char)q->name[k];
		name[k] = 0;
		int there = reg_text(p, name, val, sizeof val, NULL) >= 0;
		note("win: a driver asks for %s, %s: %s", p, name, there ? val : "not there");
		if (!there) {
			if (q->flags & 4) return 0xC0000034;    /* it has to be */
			if (q->type && q->dflt && q->flags & 0x20) {
				if (q->type == 1) *(struct ustr *)q->to = (struct ustr){ (u16)(q->n ? q->n - 2 : 0), (u16)q->n, (u16 *)(u32)q->dflt };
				else memcpy(q->to, q->dflt, q->n ? q->n : 4);
			}
			continue;
		}
		u16 *w = wide(val);
		u32 bytes = 2 * (u32)strlen(val) + 2;
		if (q->flags & 0x20) {
			struct ustr *u = q->to;
			if (!u->s) *u = (struct ustr){ (u16)(bytes - 2), (u16)bytes, w };
			else {
				u32 m = bytes < u->room ? bytes : u->room;
				memcpy(u->s, w, m);
				u->len = (u16)(m >= bytes ? bytes - 2 : m);
				free(w);
			}
		} else {
			u32 r = (u32)callw(q->routine, 6, (u32)q->name, 1u, (u32)w, bytes, (u32)ctx, (u32)q->to);
			free(w);
			if (r >> 31) return r;
		}
	}
	return 0;
}
static u32 KeTickCount[3];
static u32 NtBuildNumber = 0xF0000000 | 2195;
struct fn ntoskrnl_fns[] = {
	F(RtlInitUnicodeString), F(RtlEqualUnicodeString), F(IoCreateDevice), F(IoDeleteDevice), F(IoCreateSymbolicLink), F(IoDeleteSymbolicLink),
	F(IofCompleteRequest), F(RtlQueryRegistryValues), { "KeTickCount", KeTickCount }, { "NtBuildNumber", &NtBuildNumber },
};
const int ntoskrnl_n = sizeof ntoskrnl_fns / sizeof *ntoskrnl_fns;

/* ---- loading one, and asking it -------------------------------------------------------------- */
static struct driver *load_driver(const char *name)
{
	char key[128], path[264], *p = path;
	for (struct driver *d = drivers; d; d = d->next)
		if (!strcasecmp(d->name, name)) return d;
	snprintf(key, sizeof key, SERVICES "%s", name);
	if (reg_text(key, "ImagePath", path, sizeof path, NULL) < 0) return NULL;
	if (!strncmp(p, "\\??\\", 4)) p += 4;
	if (!strncasecmp(p, "\\SystemRoot\\", 12) || !strncasecmp(p, "system32\\", 9)) {
		char t[264];
		snprintf(t, sizeof t, "C:\\WINDOWS\\%s", p[0] == '\\' ? p + 12 : p);
		strcpy(p = path, t);
	}
	struct driver *d = calloc(1, sizeof *d);
	if (!d) return NULL;
	snprintf(d->name, sizeof d->name, "%s", name);
	d->m = load_driver_file(p);
	if (!d->m) { note("win: the driver %s can't be loaded", p); free(d); return NULL; }
	((u16 *)d->obj)[0] = 4, ((u16 *)d->obj)[1] = 0xA8;
	d->obj[3] = (u32)d->m->base, d->obj[4] = d->m->size, d->obj[11] = d->m->entry;
	snprintf(key, sizeof key, "\\REGISTRY\\MACHINE\\" SERVICES "%s", name);
	struct ustr reg;
	RtlInitUnicodeString(&reg, wide(key));
	snprintf(key, sizeof key, "\\Driver\\%s", name);
	RtlInitUnicodeString((struct ustr *)&d->obj[7], wide(key));
	static int clock;
	if (!clock++) (void)trap_14_wllll(X_WINPROC, 5L, 0L, (long)KeTickCount, 0L);
	u32 r = (u32)callw(d->m->entry, 2, (u32)d->obj, (u32)&reg);
	note("win: the driver %s says %x", name, (unsigned)r);
	if (r >> 31) { free(d); return NULL; }
	for (u32 *v = (u32 *)d->obj[1]; v; v = (u32 *)v[3]) v[7] &= ~0x80u;
	d->next = drivers;
	drivers = d;
	return d;
}

struct opened { struct driver *d; u32 *dev; u32 file[28]; };
static u32 request(struct opened *o, u32 major, u32 code, void *in, u32 nin, void *out, u32 nout, u32 *info)
{
	u32 irp[28 + 9] = { 0 }, *st = irp + 28, how = code & 3, most = nin > nout ? nin : nout, r;
	void *buf = NULL;
	if (!o->d->obj[14 + major]) { *info = 0; return major == 14 ? 0xC0000010 : 0; }
	if (major == 14 && how != 3) {
		buf = calloc(1, most + 16);
		if (!buf) return 0xC000009A;
		memcpy(buf, in, nin);
	}
	((u16 *)irp)[0] = 6, ((u16 *)irp)[1] = sizeof irp;
	irp[3] = (u32)buf;
	((u8 *)irp)[0x20] = 1, ((u8 *)irp)[0x22] = 1, ((u8 *)irp)[0x23] = 1;
	irp[15] = (u32)out;
	irp[24] = (u32)st;
	irp[25] = (u32)o->file;
	((u8 *)st)[0] = (u8)major;
	if (major == 14) st[1] = nout, st[2] = nin, st[3] = code, st[4] = how == 3 ? (u32)in : 0;
	st[5] = (u32)o->dev, st[6] = (u32)o->file;
	r = (u32)callw(o->d->obj[14 + major], 2, (u32)o->dev, (u32)irp);
	*info = irp[7];
	if (buf && out && !(irp[6] >> 30 == 3))
		memcpy(out, buf, *info < nout ? *info : nout);
	free(buf);
	return r;
}
u32 driver_ioctl(void *p, u32 code, void *in, u32 nin, void *out, u32 nout, u32 *got)
{
	u32 info = 0, r = request(p, 14, code, in, nin, out, nout, &info);
	if (tracing) note("  driver: %x in %u out %u: %x, %u", (unsigned)code, (unsigned)nin, (unsigned)nout, (unsigned)r, (unsigned)info);
	if (got) *got = info;
	return r >> 30 == 3 ? fail(r == 0xC0000010 ? 1 : r == 0xC0000022 ? 5 : r == 0xC000000D ? 87 : 31) : 1;
}
void *driver_open(const char *name)                     /* what is behind \\.\NAME */
{
	char l[64], key[128], s[16];
	snprintf(l, sizeof l, "\\DosDevices\\%s", name);
	for (int again = 0; again < 2; again++) {
		for (int i = 0; i < 8; i++)
			if (!strcasecmp(links[i][0], l) || (!strncmp(links[i][0], "\\??\\", 4) && !strcasecmp(links[i][0] + 4, name))) {
				struct opened *o = calloc(1, sizeof *o);
				u32 info;
				if (!o) return NULL;
				for (o->d = drivers; o->d; o->d = o->d->next)
					if ((o->dev = (u32 *)o->d->obj[1]) != NULL) break;      /* (one device each) */
				if (!o->d) { free(o); return NULL; }
				((u16 *)o->file)[0] = 5, ((u16 *)o->file)[1] = sizeof o->file;
				o->file[1] = (u32)o->dev;
				if (request(o, 0, 0, NULL, 0, NULL, 0, &info) >> 30 == 3) { free(o); return NULL; }
				return o;
			}
		snprintf(key, sizeof key, SERVICES "%s", name);
		if (reg_text(key, "Running", s, sizeof s, NULL) < 0 || s[0] != '1' || !load_driver(name)) break;
	}
	return NULL;
}
void driver_close(void *p) { u32 info; (void)request(p, 18, 0, NULL, 0, NULL, 0, &info), (void)request(p, 2, 0, NULL, 0, NULL, 0, &info); free(p); }

/* ---- a CD drive itself: \\\\.\\F: --------------------------------------------------------------- */
struct cdpacket { u8 c[12]; void *data; u32 max, got; u8 status, sense[18]; };
struct rawcd { u32 at; };                               /* where ReadFile goes on, in bytes */
static long packet(const u8 *cdb, int n, void *data, u32 max, struct cdpacket *p)
{
	memset(p, 0, sizeof *p);
	memcpy(p->c, cdb, n > 12 ? 12 : (size_t)n);
	p->data = data, p->max = max;
	long r = trap_14_wllll(0x560E, 2L, (long)p, 0L, 0L);
	if (tracing || cdlog) note("  cd: %02x %02x %02x%02x%02x%02x %02x %02x%02x %02x, %u: %ld, status %u, %u bytes, sense %x %02x %02x", p->c[0], p->c[1], p->c[2], p->c[3], p->c[4], p->c[5], p->c[6], p->c[7], p->c[8], p->c[9], (unsigned)max, r, p->status, (unsigned)p->got, p->sense[2] & 15, p->sense[12], p->sense[13]);
	return r;
}
void *cd_open(int drive)
{
	return (trap_14_wll(0x560D, 0L, 0L) & 0xFF) == drive ? calloc(1, sizeof(struct rawcd)) : NULL;
}
u32 cd_seek(void *v, u32 at) { ((struct rawcd *)v)->at = at; return at; }
u32 cd_readfile(void *v, void *to, u32 n, u32 *got)
{
	struct rawcd *r = v;
	struct cdpacket p;
	u32 done = 0;
	if (got) *got = 0;
	if ((r->at | n) & 2047) return fail(87);                /* whole blocks */
	u8 *b = malloc(16 * 2048);
	while (b && done < n) {
		u32 k = (n - done) / 2048, at = r->at / 2048;
		if (k > 16) k = 16;
		u8 c[12] = { 0x28, 0, (u8)(at >> 24), (u8)(at >> 16), (u8)(at >> 8), (u8)at, 0, 0, (u8)k };
		if (packet(c, 12, b, k * 2048, &p) < 0 || p.status) break;
		memcpy((u8 *)to + done, b, k * 2048);
		done += k * 2048, r->at += k * 2048;
	}
	free(b);
	if (got) *got = done;
	return done == n ? 1 : fail(23);                        /* a data error */
}
u32 cd_ioctl(void *v, u32 code, u8 *in, u32 nin, u8 *out, u32 nout, u32 *got)
{
	struct cdpacket p;
	u32 g = 0, r = 1;
	(void)v;
	switch (code) {
	case 0x4D004: case 0x4D014: {                           /* IOCTL_SCSI_PASS_THROUGH, ..._DIRECT */
		if (nin < 44) return fail(87);
		u32 len = r32(in + 12), at = r32(in + 20), sat = r32(in + 24), k = in[7];
		u8 *b = malloc(len + 16);
		if (!b) return fail(8);
		memset(b, 0, len + 16);
		if (packet(in + 28, in[6], b, len, &p) < 0) { free(b); return fail(1117); }
		if (code == 0x4D014) { if (at) memcpy((void *)at, b, p.got); }
		else if (at < nout) memcpy(out + at, b, p.got < nout - at ? p.got : nout - at);
		free(b);
		if (out != in && nout >= 44) memcpy(out, in, 44);
		if (nout >= 44) {
			out[2] = p.status;
			*(u32 *)(void *)(out + 12) = p.got;
			if (p.status && sat && sat < nout) memcpy(out + sat, p.sense, k < 18 ? k : 18);
		}
		g = code == 0x4D014 ? (nout < 44 ? nout : 44) : (at + p.got < nout ? at + p.got : nout);
		break;
	}
	case 0x41018:                                           /* IOCTL_SCSI_GET_ADDRESS */
		if (nout < 8) return fail(122);
		memset(out, 0, 8);
		out[0] = 8, out[4] = 1, g = 8;
		break;
	case 0x41010:                                           /* IOCTL_SCSI_GET_CAPABILITIES */
		if (nout < 24) return fail(122);
		memset(out, 0, 24);
		((u32 *)(void *)out)[0] = 24, ((u32 *)(void *)out)[1] = 65536, ((u32 *)(void *)out)[2] = 17, ((u32 *)(void *)out)[4] = 1, g = 24;
		break;
	case 0x24804: case 0x2D4804: case 0x74804: break;       /* ..._MEDIA_REMOVAL: the tray isn't locked, but nobody needs to know */
	case 0x24800: case 0x2D4800: case 0x74800: {            /* ..._CHECK_VERIFY */
		static const u8 c[12] = { 0 };
		if (packet(c, 12, NULL, 0, &p) < 0 || p.status) r = fail((p.sense[2] & 15) == 6 ? 1110 : 21);
		break;
	}
	case 0x24000: {                                         /* IOCTL_CDROM_READ_TOC */
		static const u8 c[12] = { 0x43, 2, 0, 0, 0, 0, 0, 804 >> 8, 804 & 255 };
		u8 *b = calloc(1, 804);
		if (!b || packet(c, 12, b, 804, &p) < 0 || p.status) r = fail(21);
		else memcpy(out, b, g = nout < 804 ? nout : 804);
		free(b);
		break;
	}
	case 0x2404C: case 0x70000: {                           /* the drive's geometry */
		static const u8 c[12] = { 0x25 };
		u8 b[8] = { 0 };
		if (nout < 24) return fail(122);
		if (packet(c, 12, b, 8, &p) < 0 || p.status) { r = fail(21); break; }
		u32 *o = (u32 *)(void *)out;
		o[0] = ((u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3]) / (64 * 32) + 1, o[1] = 0, o[2] = 11, o[3] = 64, o[4] = 32, o[5] = 2048, g = 24;
		break;
	}
	case 0x2403E: {                                         /* IOCTL_CDROM_RAW_READ: whole sectors */
		u32 at = nin >= 16 ? (u32)(*(u64 *)(void *)in / 2048) : 0, n = nin >= 16 ? r32(in + 8) : 0;
		if (!n || n * 2352 > nout) return fail(87);
		u8 c[12] = { 0xBE, 0, (u8)(at >> 24), (u8)(at >> 16), (u8)(at >> 8), (u8)at, 0, (u8)(n >> 8), (u8)n, 0xF8 }, *b = malloc(n * 2352);
		if (!b || packet(c, 12, b, n * 2352, &p) < 0 || p.status) r = fail(23);
		else memcpy(out, b, g = p.got);
		free(b);
		break;
	}
	default:
		note("win: the CD drive is asked %x, %u in, %u out", (unsigned)code, (unsigned)nin, (unsigned)nout);
		r = fail(1);
	}
	if (got) *got = g;
	return r;
}

/* ---- the service manager: a service is a key of the registry ---------------------------------- */
W static HANDLE OpenSCManagerA(const char *m, const char *db, u32 a) { (void)m, (void)db, (void)a; return handle_new(H_SERVICE, 0, NULL); }
static char *key_of(const char *name, char *key) { sprintf(key, SERVICES "%.60s", name); return key; }
W static HANDLE OpenServiceA(HANDLE m, const char *name, u32 a)
{
	char key[128], s[264];
	(void)m, (void)a;
	if (reg_text(key_of(name, key), "ImagePath", s, sizeof s, NULL) < 0) return fail(1060);         /* no such service */
	return handle_new(H_SERVICE, 1, strdup(name));
}
W static HANDLE CreateServiceA(HANDLE m, const char *name, const char *show, u32 a, u32 type, u32 start, u32 err, const char *path, const char *grp, u32 *tag, const char *dep, const char *user, const char *pw)
{
	char key[128], s[264];
	(void)m, (void)a, (void)type, (void)start, (void)err, (void)grp, (void)tag, (void)dep, (void)user, (void)pw;
	if (reg_text(key_of(name, key), "ImagePath", s, sizeof s, NULL) >= 0) return fail(1073);        /* there is one */
	(void)reg_text(key, "ImagePath", NULL, 0, path);
	(void)reg_text(key, "DisplayName", NULL, 0, show ? show : name);
	(void)reg_text(key, "Running", NULL, 0, "0");
	note("win: a service %s: %s", name, path);
	return handle_new(H_SERVICE, 1, strdup(name));
}
W static u32 StartServiceA(HANDLE h, u32 n, void *args)
{
	struct handle *p = handle_get(h, H_SERVICE);
	char key[128], s[16];
	(void)n, (void)args;
	if (!p || !p->p) return fail(6);
	if (reg_text(key_of(p->p, key), "Running", s, sizeof s, NULL) >= 0 && s[0] == '1' && load_driver(p->p)) return fail(1056);     /* it runs already */
	if (!load_driver(p->p)) return fail(2);
	(void)reg_text(key, "Running", NULL, 0, "1");
	return 1;
}
static u32 status(struct handle *p, u32 *s)
{
	char key[128], t[16];
	if (!p || !p->p) return fail(6);
	memset(s, 0, 28);
	s[0] = 1;
	s[1] = reg_text(key_of(p->p, key), "Running", t, sizeof t, NULL) >= 0 && t[0] == '1' ? 4 : 1;   /* running, stopped */
	s[2] = s[1] == 4 ? 1 : 0;
	return 1;
}
W static u32 QueryServiceStatus(HANDLE h, u32 *s) { return status(handle_get(h, H_SERVICE), s); }
W static u32 ControlService(HANDLE h, u32 what, u32 *s)
{
	struct handle *p = handle_get(h, H_SERVICE);
	char key[128];
	if (p && p->p && what == 1) (void)reg_text(key_of(p->p, key), "Running", NULL, 0, "0");
	return status(p, s);
}
W static u32 DeleteService(HANDLE h) { struct handle *p = handle_get(h, H_SERVICE); char key[128]; return p && p->p ? (void)reg_text(key_of(p->p, key), NULL, NULL, 0, ""), 1u : fail(6); }
W static u32 CloseServiceHandle(HANDLE h) { struct handle *p = handle_get(h, H_SERVICE); if (p) free(p->p), p->kind = H_FREE; return p != NULL; }

/* Who may do what: everybody everything. A descriptor without a list says so. */
W static u32 QueryServiceObjectSecurity(HANDLE h, u32 what, u32 *d, u32 room, u32 *need)
{
	(void)h, (void)what;
	if (need) *need = 20;
	if (room < 20) return fail(122);
	memset(d, 0, 20);
	d[0] = 1 | 4u << 16;
	return 1;
}
W static u32 SetServiceObjectSecurity(HANDLE h, u32 what, void *d) { (void)h, (void)what, (void)d; return 1; }
W static u32 InitializeSecurityDescriptor(u32 *d, u32 rev) { memset(d, 0, 20); d[0] = rev; return 1; }
W static u32 GetSecurityDescriptorDacl(const u32 *d, u32 *there, u32 *acl, u32 *dflt) { *there = d[0] >> 18 & 1, *acl = d[4], *dflt = 0; return 1; }
W static u32 SetSecurityDescriptorDacl(u32 *d, u32 there, u32 acl, u32 dflt) { (void)dflt; d[0] = (d[0] & ~(4u << 16)) | (there ? 4u << 16 : 0), d[4] = acl; return 1; }
W static u32 GetAclInformation(const u8 *acl, u32 *to, u32 n, u32 what)
{
	(void)n;
	if (what != 2) return fail(87);
	to[0] = acl ? (u32)(acl[4] | acl[5] << 8) : 0, to[1] = 8, to[2] = 0;
	return 1;
}
W static u32 GetAce(const u8 *acl, u32 i, const u8 **to)
{
	if (!acl || i >= (u32)(acl[4] | acl[5] << 8)) return fail(87);
	for (acl += 8; i--; acl += acl[2] | acl[3] << 8) ;
	*to = acl;
	return 1;
}
struct fn service_fns[] = {
	F(OpenSCManagerA), F(OpenServiceA), F(CreateServiceA), F(StartServiceA), F(QueryServiceStatus), F(ControlService), F(DeleteService), F(CloseServiceHandle),
	F(QueryServiceObjectSecurity), F(SetServiceObjectSecurity), F(InitializeSecurityDescriptor), F(GetSecurityDescriptorDacl), F(SetSecurityDescriptorDacl), F(GetAclInformation), F(GetAce),
};
const int service_n = sizeof service_fns / sizeof *service_fns;
