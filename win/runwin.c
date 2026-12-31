/*
 * The Windows runner: runs an unmodified Win32 program (i386, "PE") on the i386 kernel. A native ring-3 program; the
 * kernel carries it (kernel/winblob.S) and Pexec starts it in place of a Windows .EXE, with the file's path in its
 * basepage at 0x60.
 *
 * The program's code runs on the processor as it is. Its DLLs are loaded like it, from its own directory; those of
 * Windows itself are ours (kernel32.c and so on). It is told that this is Windows 98.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include <mint/basepage.h>
#include <mint/ssystem.h>
#include "win.h"
#define X_VMAP 0x5614                          /* as include/tos/vm86.h has it */

long _stksize = 64 * 1024L;
#define STACK (1024 * 1024)

struct teb *teb;
struct module *modules, *program;
char cmdline[512];

void gem_end(void);
int gem_trouble(const char *t);

/* ---- telling ------------------------------------------------------------------------------ */

#define X_LOG 0x5612
void note(const char *fmt, ...)
{
	char s[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(s, sizeof s, fmt, ap);
	va_end(ap);
	(void)__x86_trap14((long)X_LOG, (long)s);
}

static int helper;                              /* another Windows program started this one */
void trouble(const char *fmt, ...)
{
	char s[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(s, sizeof s, fmt, ap);
	va_end(ap);
	note("win: %s", s);
	(void)trap_14_wllll(0x560C, 2L, 0L, 0L, 0L);    /* the 3dfx card and the screen go back, if a game has them */
	(void)trap_14_wll(0x560A, 2L, 0L);
	const u8 *b = program ? program->base : NULL;
	if (helper && b) ;                      /* somebody's splash picture, maybe: only the log hears of it */
	else if (!b || b[*(const u32 *)(const void *)(b + 60) + 92] != 2 || !gem_trouble(s)) {
		(void)Cconws("\r\nWindows program: ");
		(void)Cconws(s);
		(void)Cconws("\r\n");
	}
	gem_end();
	(void)Pterm(127);                       /* its DLLs are not told: who knows what state they are in */
	for (;;)
		;
}

u32 fail(u32 error)
{
	teb->error = error;
	return 0;
}
u32 ticks(void) { return (u32)Ssystem(S_GETLVAL, 0x4BA, 0) * 5; }

/* ---- calling the program ------------------------------------------------------------------- */

int callw(u32 fn, int n, ...)
{
	u32 a[8], r;
	va_list ap;
	va_start(ap, n);
	for (int i = 0; i < n; i++)
		a[i] = va_arg(ap, u32);
	va_end(ap);
	/* the arguments, last first; the function takes them off, or not, if it is not quite stdcall */
	__asm__ volatile("mov %%esp, %%edi; sub %%ecx, %%esp; and $-16, %%esp\n"
	                 "1: test %%ecx, %%ecx; jz 2f; push -4(%%esi,%%ecx); sub $4, %%ecx; jmp 1b\n"
	                 "2: call *%%eax; mov %%edi, %%esp; cld"
	                 : "=a"(r), "+c"((int){ 4 * n }) : "a"(fn), "S"(a) : "edi", "edx", "memory", "cc");
	return (int)r;
}

/* ---- exceptions ---------------------------------------------------------------------------- */

#define EH_NONCONT  1
#define EH_UNWIND   2
#define EH_EXIT     4

/* A handler is called with one more in front, which tells that it was a handler's doing if something happens in there.
 * Microsoft's C++ library takes that one out and puts it back in: it has to be there. */
static int nested(struct exrec *r, struct seh *f, struct context *c, void *disp)
{
	(void)c;
	if (r->flags & (EH_UNWIND | EH_EXIT))
		return 1;
	*(struct seh **)disp = f[1].next;
	return 2;
}
static int call_handler(struct exrec *r, struct seh *f, struct context *c, u32 *disp)
{
	struct seh mark[2] = { { teb->seh, nested }, { f, NULL } };
	int v;
	teb->seh = mark;
	v = f->handler(r, f, c, disp);
	teb->seh = mark[0].next;
	return v;
}

static const char *base_name(const char *p);
void raise_ex(struct exrec *r, struct context *c)
{
	u32 disp = 0;
	for (struct seh *f = teb->seh; f != (struct seh *)INVALID && f; f = f->next) {
		if ((u32)f < teb->stackbase || (u32)f >= teb->stacktop)
			break;
		if (call_handler(r, f, c, &disp) == 0) {          /* go on where it happened */
			if (r->flags & EH_NONCONT)
				break;
			return;
		}
	}
	if (r->code == 0xE06D7363)
		trouble("a C++ exception nobody handles");
	note("win: eax %x ebx %x ecx %x edx %x esi %x edi %x ebp %x esp %x", (unsigned)c->eax, (unsigned)c->ebx, (unsigned)c->ecx, (unsigned)c->edx, (unsigned)c->esi, (unsigned)c->edi, (unsigned)c->ebp, (unsigned)c->esp);
	for (struct module *q = modules; q; q = q->next)
		if (q->base) note("win: %s at %x, %x bytes", base_name(q->path), (unsigned)q->base, (unsigned)q->size);
	if (c->esp >= teb->stackbase && c->esp + 64 < teb->stacktop)
		for (int i = 0; i < 16; i += 4) {
			const u32 *w = (const u32 *)c->esp + i;
			note("win: %x: %x %x %x %x", (unsigned)(u32)w, (unsigned)w[0], (unsigned)w[1], (unsigned)w[2], (unsigned)w[3]);
		}
	struct module *m = module_at(r->addr);
	const char *n = m ? strrchr(m->path, '\\') : NULL;
	trouble("exception %08x at %08x (%s+%x)", r->code, r->addr, n ? n + 1 : m ? m->path : "?", m ? r->addr - (u32)m->base : 0);
}

/* A fault of the program comes here from the kernel, with these on its stack; what they hold afterwards is loaded again. */
struct fault { u32 vec, err, cr2, edi, esi, ebp, back, ebx, edx, ecx, eax, eip, eflags, esp; };

/* What a driver may do and we may not. No debugger is there, so its registers are as after a reset. */
static int privileged(struct fault *f)
{
	const u8 *p = (const u8 *)f->eip;
	u32 *const reg[8] = { &f->eax, &f->ecx, &f->edx, &f->ebx, &f->esp, &f->ebp, &f->esi, &f->edi };
	struct module *m = module_at(f->eip);
	static int told;
	if (m && m->driver && tracing && told++ < 40) note("  driver: %02x %02x %02x at +%x, fault %u", p[0], p[1], p[2], (unsigned)(f->eip - (u32)m->base), (unsigned)f->vec);
	if (!m || !m->driver) return 0;
	if (f->vec == 14 && p[0] == 0x8B && p[1] < 0x40 && (p[1] & 7) != 4 && (p[1] & 7) != 5) {
		/* The interrupt table: are steps and breakpoints a debugger's? No: the handlers are where a Windows
		 * without one has them, as far apart as Wine says too. */
		struct { u16 n; u32 at; } __attribute__((packed)) t;
		__asm__ volatile("sidt %0" : "=m"(t));
		u32 off = f->cr2 - t.at, v = 0x80468E00;
		if (off > 0x7FC || off & 3) return 0;
		if (!(off & 4)) v = 8u << 16 | (off == 8 ? 0x100 : off == 16 ? 0x11E : off == 24 ? 0x500 : 0x1000 + off * 4);
		*reg[p[1] >> 3] = v;
		f->eip += 2;
		return 1;
	}
	if (f->vec != 13) return 0;
	if (p[0] == 0xFA || p[0] == 0xFB) { f->eip++; return 1; }               /* cli, sti */
	if (p[0] != 0x0F || p[1] < 0x20 || p[1] > 0x23) return 0;
	int n = p[2] >> 3 & 7;
	if (p[1] == 0x21) *reg[p[2] & 7] = n == 6 || n == 4 ? 0xFFFF0FF0 : n == 7 || n == 5 ? 0x400 : 0;
	if (p[1] == 0x20) *reg[p[2] & 7] = n == 0 ? 0x80010031 : 0;
	f->eip += 3;
	return 1;
}
static void __attribute__((used)) fault(struct fault *f)
{
	struct exrec r = { 0xC0000005, 0, NULL, f->eip, 0, { 0 } };
	struct context c;
	const u8 *p = (const u8 *)f->eip;
	if (f->vec == 32) {                             /* the timer: somebody else's turn, if this is the program's own code */
		struct module *m = nthreads > 1 ? module_at(f->eip) : NULL;
		if (m && !m->driver) strands_turn();
	} else if (!privileged(f)) {
		switch (f->vec) {
		case 0: r.code = 0xC0000094; break;
		case 1: r.code = 0x80000004; break;
		case 3: r.code = 0x80000003, r.addr = --f->eip, r.n = 1; break;
		case 4: r.code = 0xC0000095; break;
		case 5: r.code = 0xC000008C; break;
		case 6: r.code = 0xC000001D; break;
		case 14: r.n = 2, r.info[0] = f->err >> 1 & 1, r.info[1] = f->cr2; break;
		case 16: r.code = 0xC0000090; break;
		default:
			if (p[0] == 0xFA || p[0] == 0xFB || p[0] == 0xF4 || (p[0] >= 0x6C && p[0] <= 0x6F) || (p[0] >= 0xE4 && p[0] <= 0xE7) ||
			    (p[0] >= 0xEC && p[0] <= 0xEF) || (p[0] == 0x0F && ((p[1] >= 0x20 && p[1] <= 0x23) || p[1] == 0x30 || p[1] == 0x32 || p[1] == 6 || p[1] == 8 || p[1] == 9)))
				r.code = 0xC0000096;            /* a privileged instruction */
			else
				r.n = 2, r.info[1] = INVALID;
		}
		if (tracing) note("%08x exception %x (%x)", (unsigned)f->eip, (unsigned)r.code, (unsigned)f->cr2);
		if (tracing) {                          /* what on its stack looks like the way back */
			char l[200] = "  from";
			for (u32 i = 0, k = 6; i < 300 && k < 180; i++) {
				u32 v = ((const u32 *)f->esp)[i];
				if (program && v > (u32)program->base + 4096 && v < (u32)program->base + program->size && ((const u8 *)v)[-5] == 0xE8) k += (u32)sprintf(l + k, " %x", (unsigned)v);
			}
			note("%s", l);
		}
		memset(&c, 0, sizeof c);
		c.flags = 0x10007;
		c.edi = f->edi, c.esi = f->esi, c.ebx = f->ebx, c.edx = f->edx, c.ecx = f->ecx, c.eax = f->eax;
		c.ebp = f->ebp, c.eip = f->eip, c.eflags = f->eflags, c.esp = f->esp;
		c.cs = 0x1B, c.ss = c.ds = c.es = 0x23, c.fs = 0x3B;
		static int told;
		if (told++ < 3) {                       /* the first ones for the log: a game's own report may hide them */
			const u32 *w = (const u32 *)c.esp;
			note("win: thread %u: fault %u at %x (%x): eax %x ebx %x ecx %x edx %x esi %x edi %x ebp %x esp %x", (unsigned)teb->tid, (unsigned)f->vec, (unsigned)f->eip, (unsigned)f->cr2,
				(unsigned)c.eax, (unsigned)c.ebx, (unsigned)c.ecx, (unsigned)c.edx, (unsigned)c.esi, (unsigned)c.edi, (unsigned)c.ebp, (unsigned)c.esp);
			for (int i = 0; i < 24 && c.esp >= teb->stackbase && c.esp + 96 < teb->stacktop; i += 8)
				note("win:  %x %x %x %x %x %x %x %x", (unsigned)w[i], (unsigned)w[i + 1], (unsigned)w[i + 2], (unsigned)w[i + 3], (unsigned)w[i + 4], (unsigned)w[i + 5], (unsigned)w[i + 6], (unsigned)w[i + 7]);
		}
		raise_ex(&r, &c);
		f->edi = c.edi, f->esi = c.esi, f->ebx = c.ebx, f->edx = c.edx, f->ecx = c.ecx, f->eax = c.eax;
		f->ebp = c.ebp, f->eip = c.eip, f->eflags = c.eflags, f->esp = c.esp;
	}
	(void)trap_14_wllll(X_WINPROC, 7L, 0L, (long)f, 0L);    /* on, with these registers; it doesn't come back */
}
void fault_in(void);
__asm__("fault_in: push %esp; call fault; hlt");

W void RaiseException(u32 code, u32 flags, u32 n, const u32 *info);
W void RaiseException(u32 code, u32 flags, u32 n, const u32 *info)
{
	struct exrec r = { code, flags & EH_NONCONT, NULL, (u32)__builtin_return_address(0), n > 15 ? 15 : info ? n : 0, { 0 } };
	struct context c;
	memset(&c, 0, sizeof c);
	c.flags = 0x10007;
	c.eip = r.addr;
	c.ebp = *(u32 *)__builtin_frame_address(0);
	c.esp = (u32)__builtin_frame_address(0) + 8 + 16;
	c.cs = 0x1B;
	c.ss = c.ds = c.es = 0x23;
	c.fs = 0x3B;
	for (u32 i = 0; i < r.n; i++)
		r.info[i] = info[i];
	raise_ex(&r, &c);
}

/* The handlers down to `to' are told to clear up, and taken out. */
W u32 RtlUnwind(struct seh *to, u32 ip, struct exrec *r, u32 value);
W u32 RtlUnwind(struct seh *to, u32 ip, struct exrec *r, u32 value)
{
	struct exrec own = { 0xC0000027, 0, NULL, (u32)__builtin_return_address(0), 0, { 0 } };
	struct context c;
	u32 disp = 0;
	(void)ip;
	memset(&c, 0, sizeof c);
	c.flags = 0x10007;
	c.eip = (u32)__builtin_return_address(0);
	c.ebp = *(u32 *)__builtin_frame_address(0);
	c.esp = (u32)__builtin_frame_address(0) + 8 + 16;
	if (!r)
		r = &own;
	r->flags |= EH_UNWIND | (to ? 0 : EH_EXIT);
	while (teb->seh != (struct seh *)INVALID && teb->seh != to) {
		struct seh *f = teb->seh;
		(void)call_handler(r, f, &c, &disp);
		teb->seh = f->next;
	}
	return value;
}

/* ---- modules ------------------------------------------------------------------------------- */

static u16 r16(const u8 *p) { return *(const u16 *)(const void *)p; }
static u32 r32(const void *p) { return *(const u32 *)p; }

static const char *base_name(const char *p)
{
	const char *b = p;
	for (; *p; p++)
		if (*p == '\\' || *p == '/' || *p == ':')
			b = p + 1;
	return b;
}

struct module *module_at(u32 a)
{
	for (struct module *m = modules; m; m = m->next)
		if (m->base && a - (u32)m->base < m->size)
			return m;
	return NULL;
}

static struct module *find_module(const char *name)
{
	char n[64];
	snprintf(n, sizeof n, "%s%s", base_name(name), strchr(base_name(name), '.') ? "" : ".DLL");
	for (struct module *m = modules; m; m = m->next)
		if (!strcasecmp(base_name(m->path), n))
			return m;
	return NULL;
}

int find_module_(const char *name) { return find_module(name) != NULL; }

/* A function that is not there: called, it says its name. */
static W void missing(const char *what) { trouble("it needs %s, which is not there yet", what); }
static u32 stub(const char *dll, const char *name)
{
	u8 *p = malloc(strlen(dll) + strlen(name) + 16);
	if (!p)
		return 0;
	sprintf((char *)p + 11, "%s: %s", dll, name);
	p[0] = 0x68;                            /* push the text; call missing */
	*(u32 *)(void *)(p + 1) = (u32)p + 11;
	p[5] = 0xE8;
	*(u32 *)(void *)(p + 6) = (u32)missing - ((u32)p + 10);
	return (u32)p;
}

/* With a file WINTRACE beside the program, or on C:, each call of a function of ours goes to the log, but not one after the other
 * for the same name. */
int tracing, cdlog;
static W void traced(const char *what, const u32 *regs)
{
	static const char *last;
	static int same;
	const u32 *a = regs + 9;
	if (tracing < 2 && strncmp(program->path, "E:\\Unreal", 9) && (!strcmp(what, "PeekMessageA") || !strcmp(what, "UpdateWindow") || !strcmp(what, "ReadFile") || !strcmp(what, "WriteFile")))
		return;                         /* a file being copied */
	static const char *const named[] = { "CreateFileA", "GetModuleHandleA", "LoadLibraryA", "LoadLibraryExA", "CreateProcessA", "OpenFileMappingA", "RegOpenKeyExA", "GetFileAttributesA", "GetDriveTypeA" };
	for (u32 i = 0; i < sizeof named / sizeof *named; i++)
		if (!strcmp(what, named[i])) {
			u32 k = i == 4 && !a[0] ? 1 : i == 5 ? 2 : i == 6 ? 1 : 0;
			note("%08x %s '%.90s' %x %x", (unsigned)regs[8], what, a[k] > 0x10000 ? (const char *)a[k] : "-", (unsigned)a[1], (unsigned)a[2]);
			last = NULL;
			return;
		}
	if (what == last) {
		same++;
		return;
	}
	if (same)
		note("  ... %d more", same);
	same = 0, last = what;
	note("%08x %s %x %x %x %x", (unsigned)regs[8], what, (unsigned)a[0], (unsigned)a[1], (unsigned)a[2], (unsigned)a[3]);
}
static u32 trace_stub(const char *name, u32 f)
{
	static const char *const dull[] = { "CriticalSection", "HeapAlloc", "HeapFree", "Interlocked", "Tls", "LastError", "ToMultiByte", "ToWideChar", "IofCompleteRequest", "QueryPerformance", "GetTickCount", "timeGetTime" };
	for (u32 i = 0; tracing < 2 && i < sizeof dull / sizeof *dull; i++)
		if (strstr(name, dull[i])) return f;    /* all the time, and it says nothing */
	u8 *p = malloc(24);
	if (!p)
		return f;
	p[0] = 0x60, p[1] = 0x89, p[2] = 0xE0, p[3] = 0x50, p[4] = 0x68;        /* pusha; mov eax, esp; push eax; push name */
	*(u32 *)(void *)(p + 5) = (u32)name;
	p[9] = 0xE8;                            /* call traced; popa; jmp f */
	*(u32 *)(void *)(p + 10) = (u32)traced - ((u32)p + 14);
	p[14] = 0x61, p[15] = 0xE9;
	*(u32 *)(void *)(p + 16) = f - ((u32)p + 20);
	return (u32)p;
}

u32 proc_addr(struct module *m, const char *name)
{
	char num[8];
	u32 ord = (u32)name < 65536 ? (u32)name : 0;
	if (m->ours) {
		int lo = 0, hi = m->ours->n - 1;
		if (ord) {
			sprintf(num, "#%u", (unsigned)ord);
			name = num;
		}
		while (lo <= hi) {
			int k = (lo + hi) / 2, c = strcmp(name, m->ours->f[k].name);
			if (!c)
				return m->ours->at && strcmp(name, "KeTickCount") && strcmp(name, "NtBuildNumber") ? m->ours->at + 4096 + (u32)k * 16 : (u32)m->ours->f[k].f;
			if (c < 0)
				hi = k - 1;
			else
				lo = k + 1;
		}
		return 0;
	}
	const u8 *b = m->base, *o = b + r32(b + 60) + 24;
	u32 at = r32(o + 96), len = r32(o + 100), rva = 0;
	if (!at)
		return 0;
	const u8 *e = b + at;
	const u32 *fns = (const u32 *)(const void *)(b + r32(e + 28)), *names = (const u32 *)(const void *)(b + r32(e + 32));
	const u16 *ords = (const u16 *)(const void *)(b + r32(e + 36));
	if (ord) {
		ord -= r32(e + 16);
		if (ord < r32(e + 20))
			rva = fns[ord];
	} else {
		int lo = 0, hi = (int)r32(e + 24) - 1;
		while (lo <= hi) {
			int k = (lo + hi) / 2, c = strcmp(name, (const char *)b + names[k]);
			if (!c) {
				rva = fns[ords[k]];
				break;
			}
			if (c < 0)
				hi = k - 1;
			else
				lo = k + 1;
		}
	}
	if (!rva)
		return 0;
	if (rva - at < len) {                   /* passed on: "OTHER.Name" */
		char d[64];
		const char *f = (const char *)b + rva, *dot = strchr(f, '.');
		if (!dot || dot - f > 58)
			return 0;
		sprintf(d, "%.*s.DLL", (int)(dot - f), f);
		struct module *t = load_module(d);
		return t ? proc_addr(t, dot[1] == '#' ? (const char *)atoi(dot + 2) : dot + 1) : 0;
	}
	return (u32)b + rva;
}

static int tls_count;

/* Everything the image refers to is put right: addresses, imports, thread data. */
static int bind(struct module *m)
{
	u8 *b = m->base, *o = b + r32(b + 60) + 24;
	u32 delta = (u32)b - r32(o + 28), at = r32(o + 136), end = at + r32(o + 140);
	if (delta && !at) {
		note("win: %s can't be moved", m->path);
		return 0;
	}
	while (delta && at < end) {
		u32 page = r32(b + at), n = r32(b + at + 4);
		if (n < 8)
			break;
		for (u32 i = 8; i < n; i += 2) {
			u16 v = r16(b + at + i);
			if (v >> 12 == 3)
				*(u32 *)(void *)(b + page + (v & 0xFFF)) += delta;
		}
		at += n;
	}
	for (at = r32(o + 104); at && r32(b + at + 12); at += 20) {
		const char *dll = (const char *)b + r32(b + at + 12);
		u32 names = r32(b + at), iat = r32(b + at + 16);
		struct module *d = load_module(dll);
		if (!d)
			note("win: no %s for %s", dll, base_name(m->path));
		for (u32 i = 0;; i += 4) {
			u32 v = r32(b + (names ? names : iat) + i), f;
			char num[12];
			if (!v)
				break;
			const char *name = (const char *)b + v + 2;
			f = d ? proc_addr(d, v >> 31 ? (const char *)(v & 0xFFFF) : name) : 0;
			if (!f) {
				if (v >> 31) {
					sprintf(num, "#%u", (unsigned)(v & 0xFFFF));
					name = num;
				}
				f = stub(dll, name);
			} else if (tracing && d->ours && !(v >> 31) && strcmp(name, "KeTickCount") && strcmp(name, "NtBuildNumber"))    /* (those are data) */
				f = trace_stub(name, f);
			*(u32 *)(void *)(b + iat + i) = f;
		}
	}
	if ((at = r32(o + 168)) != 0) {         /* __declspec(thread) */
		const u32 *t = (const u32 *)(const void *)(b + at);
		u32 n = t[1] - t[0];
		u8 *d = calloc(1, n + t[4] + 16);
		if (!d || tls_count == 64)
			return 0;
		memcpy(d, (const void *)t[0], n);
		m->tls = tls_count++;
		m->tlsdir = (u32)t;
		*(u32 *)t[2] = (u32)m->tls;
		teb->tls[m->tls] = d;
	}
	return 1;
}

static struct module *add_module(const char *path)
{
	struct module *m = calloc(1, sizeof *m), **e = &modules;
	if (m) {
		strncpy(m->path, path, sizeof m->path - 1);
		m->refs = 1;
		while (*e)
			e = &(*e)->next;
		*e = m;
	}
	return m;
}

static void drop_module(struct module *m)
{
	for (struct module **e = &modules; *e; e = &(*e)->next)
		if (*e == m) {
			*e = m->next;
			if (m->base)
				(void)Mfree(m->base);
			free(m);
			return;
		}
}

static struct module *map_file(const char *path)
{
	u8 h[4096];
	long fd = Fopen(path, 0), n;
	if (fd < 0)
		return NULL;
	n = Fread((short)fd, (long)sizeof h, h);
	u32 pe = n > 64 && h[0] == 'M' && h[1] == 'Z' ? r32(h + 60) : 0;
	const u8 *o = h + pe + 24;
	if (!pe || pe > sizeof h - 1024 || r32(h + pe) != 0x4550 || r16(h + pe + 4) != 0x14C || r16(o) != 0x10B) {
		(void)Fclose((short)fd);
		fail(193);                      /* not a Win32 program */
		return NULL;
	}
	u32 size = (r32(o + 56) + 4095) & ~4095u;
	struct module *m = add_module(path);
	long at = Mxalloc((long)size, 3);
	if (!m || at <= 0) {
		(void)Fclose((short)fd);
		fail(8);                        /* no memory */
		return NULL;
	}
	m->base = (u8 *)at;
	/* The program itself, and what can't be moved, go where they were made for; the rest is moved */
	if (!program || !r32(o + 136)) {
		u32 want = r32(o + 28);
		if (trap_14_wlll(X_VMAP, (long)want, 0L, (long)size) == 0) {   /* the window's own memory */
			(void)Mfree(at);
			m->base = (u8 *)want;
		} else if (trap_14_wlll(X_VMAP, (long)want, at, (long)size) == 0)
			m->base = (u8 *)want;
	}
	m->size = size;
	memset(m->base, 0, size);
	memcpy(m->base, h, r32(o + 60) < (u32)n ? r32(o + 60) : (u32)n);
	m->entry = r32(o + 16) ? (u32)m->base + r32(o + 16) : 0;
	const u8 *s = o + r16(h + pe + 20);
	for (int i = 0; i < r16(h + pe + 6); i++, s += 40) {
		u32 va = r32(s + 12), len = r32(s + 16);
		if (!len || !r32(s + 20))
			continue;
		if (va + len > size)
			len = size - va;
		(void)Fseek((long)r32(s + 20), (short)fd, 0);
		(void)Fread((short)fd, (long)len, m->base + va);
	}
	(void)Fclose((short)fd);
	return m;
}

struct module *load_driver_file(const char *path)
{
	struct module *m = map_file(path);
	if (m && !bind(m)) { drop_module(m); m = NULL; }
	if (m) m->driver = m->started = 1;
	return m;
}

static int start_module(struct module *m)       /* DllMain */
{
	if (m->started || m->ours || m == program)
		return 1;
	m->started = 1;
	return !m->entry || callw(m->entry, 3, (u32)m->base, 1u, 0u);
}

/* Microsoft's libraries for C and C++ belong to Windows, and programs count on them there. Ours come from the first
 * program that brings them along, as its installer would have copied them. */
static void share(const char *path)
{
	static const char *const them[] = { "MSVCRT.DLL", "MSVCRT20.DLL", "MSVCRT40.DLL", "MSVCIRT.DLL", "MSVCP50.DLL", "MSVCP60.DLL", "MFC40.DLL", "MFC42.DLL" };
	const char *b = base_name(path);
	char to[48];
	u32 i = 0;
	while (i < sizeof them / sizeof *them && strcasecmp(b, them[i])) i++;
	if (i == sizeof them / sizeof *them || !strncasecmp(path, "C:\\WINDOWS\\", 11)) return;
	sprintf(to, "C:\\WINDOWS\\SYSTEM\\%s", them[i]);
	if (Fattrib(to, 0, 0) >= 0) return;
	long f = Fopen(path, 0), n, good = 1;
	if (f < 0) return;
	(void)Dcreate("C:\\WINDOWS");
	(void)Dcreate("C:\\WINDOWS\\SYSTEM");
	long t = Fcreate(to, 0);
	u8 *buf = malloc(32768);
	if (t >= 0) {
		while (good && buf && (n = Fread((short)f, 32768, buf)) > 0) good = Fwrite((short)t, n, buf) == n;
		(void)Fclose((short)t);
		if (!good || !buf) (void)Fdelete(to);
		else note("win: %s is there for all programs now", to);
	}
	free(buf);
	(void)Fclose((short)f);
}

struct module *load_module(const char *name)
{
	char path[300];
	struct module *m = find_module(name);
	if (m) {
		m->refs++;
		return m;
	}
	const char *b = base_name(name);
	const char *ext = strchr(b, '.') ? "" : ".DLL";
	snprintf(path, sizeof path, "%s%s", b, ext);
	for (const struct dll *d = dlls; d->name; d++)
		if (!strcasecmp(d->name, path)) {
			if ((m = add_module(d->name)) != NULL)
				m->ours = d;
			return m;
		}
	/* Glide is the one for this PC's card, wherever a game's own is: GOG's games bring one for the graphics cards of today */
	if (!strcasecmp(path, "GLIDE2X.DLL") && Fattrib("C:\\WINDOWS\\SYSTEM\\GLIDE2X.DLL", 0, 0) >= 0)
		strcpy(path, "C:\\WINDOWS\\SYSTEM\\GLIDE2X.DLL");
	else if (b != name)
		snprintf(path, sizeof path, "%s%s", name, ext);
	else
		snprintf(path, sizeof path, "%.*s%s%s", program ? (int)(base_name(program->path) - program->path) : 0, program ? program->path : "", b, ext);
	if (!(m = map_file(path)) && b == name) {
		snprintf(path, sizeof path, "%s%s", b, ext);
		m = map_file(path);
	}
	if (!m && b == name) {                          /* Windows's own places, then PATH */
		const char *w = is_nt ? "C:\\WINDOWS\\SYSTEM32;C:\\WINDOWS\\SYSTEM;C:\\WINDOWS" : "C:\\WINDOWS\\SYSTEM;C:\\WINDOWS";
		for (int k = 0; k < 2 && !m; k++, w = win_env("PATH"))
			while (*w && !m) {
				int n = (int)strcspn(w, ";");
				snprintf(path, sizeof path, "%.*s%s%s%s", n, w, n && w[n - 1] == '\\' ? "" : "\\", b, ext);
				if (n && Fattrib(path, 0, 0) >= 0) m = map_file(path);
				w += n + (w[n] == ';');
			}
	}
	if (!m) {
		if (!teb->error)
			fail(126);              /* no such module */
		return NULL;
	}
	if (!bind(m) || !start_module(m)) {
		drop_module(m);
		fail(1114);
		return NULL;
	}
	share(m->path);
	return m;
}

void unload_module(struct module *m)
{
	if (--m->refs > 0 || m == program)
		return;
	m->refs = 1;                            /* (others may have pointers into it: it stays) */
}

/* Protected programs (SafeDisc: a section .txt2) reach into the kernel of a Windows 98, which let them; on a Windows 2000
 * they go by their driver. So they and their children get that one. */
int is_nt;
static int guarded(const struct module *m)      /* it is the protection's */
{
	const u8 *h = m->base + r32(m->base + 60), *s = h + 24 + r16(h + 20);
	for (int i = 0; i < r16(h + 6); i++, s += 40)
		if (!memcmp(s, ".txt2\0\0\0", 8)) return 1;
	return 0;
}
/* The protected program itself, in a process of its own, was made for Windows 98 as well, which is the one we know better. */
static int wary;                                /* the program started here is the protection's: all see 2000 */
int sees_nt(u32 caller)
{
	struct module *m = is_nt ? module_at(caller) : NULL;
	return is_nt && (wary || !m || m->ours || guarded(m));
}
static void which_windows(void)
{
	wary = is_nt = guarded(program);
	if (is_nt) {
		(void)setenv("WINNT", "1", 1);
		(void)Dcreate("C:\\WINDOWS");
		(void)Dcreate("C:\\WINDOWS\\SYSTEM32");
		(void)Dcreate("C:\\WINDOWS\\SYSTEM32\\DRIVERS");
	}
	is_nt |= getenv("WINNT") != NULL;
}

static int paused;                              /* WINPAUSE in the environment (CreateProcess) */

/* ---- start --------------------------------------------------------------------------------- */

static void run(void)
{
	if (!bind(program))
		trouble("it can't be loaded");
	win_exit(callw(program->entry, 0));
}

/* Started paused (CREATE_SUSPENDED): whoever did that may change the image, the registers and what is on the stack. So the
 * program's stack is left alone meanwhile; then its DLLs are loaded, below where its stack pointer is, and it goes on with
 * the registers it has been given. `begin' is where a program begins, with its entry in EAX. */
struct paused in_pause __attribute__((used));
void begin(void), go_on(void);
static void __attribute__((used)) begun(u32 entry) { win_exit(callw(entry, 0)); }
static void __attribute__((used)) loaded(void)
{
	if (!bind(program))
		trouble("it can't be loaded");
}
__asm__(
	"begin: push %eax; call begun\n"
	"go_on: mov in_pause+0xCC, %esp; sub $256, %esp; and $-16, %esp; call loaded\n"
	"mov in_pause+0xCC, %esp\n"
	"push in_pause+0xC0; push in_pause+0xC8; popf\n"
	"mov in_pause+0xA4, %edi; mov in_pause+0xA8, %esi; mov in_pause+0xAC, %ebx; mov in_pause+0xB0, %edx\n"
	"mov in_pause+0xB4, %ecx; mov in_pause+0xB8, %eax; mov in_pause+0xBC, %ebp; ret");
_Static_assert(offsetof(struct paused, c.edi) == 0xA4 && offsetof(struct paused, c.eip) == 0xC0 && offsetof(struct paused, c.esp) == 0xCC, "go_on's offsets");
static void wait_paused(void)                   /* on another stack */
{
	struct paused *p = &in_pause;
	struct context *c = &p->c;
	c->flags = 0x1003F;
	c->eax = program->entry, c->ebx = (u32)teb->peb, c->eip = (u32)begin, c->esp = teb->stacktop - 64, c->eflags = 0x202;
	__asm__ volatile("mov %%cs, %0; mov %%ds, %1; mov %%fs, %2" : "=r"(c->cs), "=r"(c->ds), "=r"(c->fs));
	c->ss = c->es = c->ds;
	c->fp.cw = 0xFFFF027F, c->fp.sw = 0xFFFF0000, c->fp.tw = 0xFFFFFFFF;
	*(u32 *)(teb->peb + 8) = (u32)program->base;
	p->waits = 1;
	(void)trap_14_wllll(X_WINPROC, 2L, 0L, (long)p, 0L);
	while (!*(volatile u32 *)&p->go)
		(void)Fselect(10, 0L, 0L, 0L);
	p->waits = 0;
}

void dlls_init(void);
void dlls_place(void);
void kernel_init(void);
void user_init(void);
int main(void)
{
	const char *path = *(const char **)((char *)_base + 0x60);
	static void *tls[64];
	const u8 *tail = (const u8 *)_base + 128;
	char full[300];
	u32 sel;

	if (!path) {
		(void)Cconws("This runs Windows programs: start one.\r\n");
		return 1;
	}
	(void)Pdomain(1);                       /* long file names */
	teb = calloc(1, 4096);
	u8 *stack = (u8 *)Mxalloc((long)STACK, 3);
	if (!teb || (long)stack <= 0)
		return -39;
	teb->seh = (struct seh *)INVALID;
	teb->stackbase = (u32)stack;
	teb->stacktop = (u32)stack + STACK;
	teb->self = teb;
	teb->pid = (u32)Pgetpid();
	teb->tid = teb->pid << 8 | 1;
	teb->tls = tls;
	teb->peb = (u8 *)teb + 2048;
	sel = (u32)__x86_trap14((long)0x5613, (long)teb);
	__asm__ volatile("mov %w0, %%fs" : : "r"(sel));

	if (path[0] && path[1] == ':')
		strncpy(full, path, sizeof full - 1);
	else {
		char dir[200];
		int d = Dgetdrv();
		(void)Dgetpath(dir, 0);
		snprintf(full, sizeof full, "%c:%s%s%s", 'A' + d, path[0] == '\\' ? "" : dir, path[0] == '\\' ? "" : "\\", path);
	}
	snprintf(cmdline, sizeof cmdline, "\"%s\"%s%.*s", full, tail[0] && tail[0] < 126 && tail[1] != ' ' ? " " : "", tail[0] < 126 ? tail[0] : 0, tail + 1);
	{                                       /* a Windows program's child gets them so (CreateProcessA) */
		char *w = getenv("WINARGS");
		if (w) {
			snprintf(cmdline, sizeof cmdline, "\"%s\"%s%s", full, *w ? " " : "", w);
			unsetenv("WINARGS");
			helper = !getenv("WINPAUSE");
		}
	}
	if (getenv("WINPAUSE")) {
		paused = 1;
		unsetenv("WINPAUSE");
	}
	(void)trap_14_wllll(X_WINPROC, 4L, 0L, (long)fault_in, 0L);
	dlls_init();
	dlls_place();
	kernel_init();
	user_init();
	cdlog = Fattrib("C:\\WINCDLOG", 0, 0) >= 0;
	tracing = Fattrib("WINTRACE", 0, 0) >= 0 || Fattrib("C:\\WINTRACE", 0, 0) >= 0;
	if (cdlog && paused) tracing = 1;
	program = map_file(full);
	if (!program)
		trouble("%s: not a program this can run", full);
	which_windows();
	if (is_nt) {                            /* the page all programs see of an NT's kernel */
		static const char root[] = "C:\\WINDOWS";
		long at = Mxalloc(8192L, 3);
		u32 *k = (u32 *)((at + 4095) & ~4095L);
		if (at > 0) {
			memset(k, 0, 4096);
			k[1] = 5u << 24;                /* 5 ms a tick */
			for (int i = 0; root[i]; i++) ((u16 *)k)[24 + i] = (u8)root[i];
			k[0x264 / 4] = 1, k[0x268 / 4] = 1, k[0x26C / 4] = 5;           /* a workstation, 5.0 */
			(void)trap_14_wllll(X_WINPROC, 5L, 0L, (long)k, 0L);
			if (trap_14_wlll(X_VMAP, 0x7FFE0000L, (long)k, 4096L) < 0) note("win: no page at 7FFE0000");
		}
	}
	(void)load_module("NTDLL.DLL");          /* these two are always there */
	(void)load_module("KERNEL32.DLL");
	if (paused) {
		wait_paused();
		go_on();
	}
	__asm__ volatile("mov %0, %%esp; xor %%ebp, %%ebp; call *%1" : : "r"(teb->stacktop - 64), "r"(run) : "memory");
	return 0;
}
