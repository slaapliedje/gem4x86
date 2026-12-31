/* The Windows runner's parts share this: Win32 as programs see it (i386, stdcall), by Microsoft's documentation; where
 * that says too little, by how Wine behaves. No code of either is in here. */
#ifndef WIN_H
#define WIN_H
#include <stddef.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef u32 HANDLE;
#define W __attribute__((stdcall))              /* what programs call */
#define INVALID 0xFFFFFFFFu

/* A thread's block, at fs:0 */
struct teb {
	struct seh *seh;                        /* 00: exception handlers, innermost first */
	u32 stacktop, stackbase;                /* 04, 08 */
	u32 r1[3];
	struct teb *self;                       /* 18 */
	u32 r2, pid, tid, r3;                   /* 20: process, 24: thread */
	void **tls;                             /* 2C: the modules' __declspec(thread) data */
	void *peb;                              /* 30 */
	u32 error;                              /* 34: GetLastError */
	u32 r4[50];
	void *slots[64];                        /* TlsAlloc's */
};
extern struct teb *teb;
u32 fail(u32 error);                            /* sets it, returns 0 */

struct exrec { u32 code, flags; struct exrec *next; u32 addr, n, info[15]; };
struct context {
	u32 flags, dr[6];
	struct { u32 cw, sw, tw, eip, cs, dp, ds; u8 regs[80]; u32 cr0; } fp;
	u32 gs, fs, es, ds, edi, esi, ebx, edx, ecx, eax, ebp, eip, cs, eflags, esp, ss;
};
/* A program somebody else started paused: here, until go is set, it waits with its registers (X_WINPROC tells where) */
struct paused { u32 go, waits; struct context c; };
#define X_WINPROC 0x5616
struct seh { struct seh *next; int (*handler)(struct exrec *, struct seh *, struct context *, void *); };
void raise_ex(struct exrec *r, struct context *c);

/* A DLL of ours: its functions by name, sorted; those by number have a #. One name may have two entries here: more */
struct fn { const char *name; const void *f; };
struct dll { const char *name; struct fn *f; int n; u32 at; };          /* at: its image, the same in every program */
extern struct dll dlls[];

/* A program or DLL in memory */
struct module {
	struct module *next;
	char path[260];
	u8 *base;
	u32 size, entry;
	int refs, started, tls, driver, nothreads;      /* nothreads: it doesn't want to be told of them */
	u32 tlsdir;                             /* where its image has its thread data, 0: none */
	const struct dll *ours;                 /* one of ours has no image */
};
extern struct module *modules, *program;
struct module *load_module(const char *name);   /* NULL: teb->error says why */
void unload_module(struct module *m);
struct module *load_driver_file(const char *path);
long reg_text(const char *path, const char *name, char *to, u32 room, const char *set);        /* a text of HKEY_LOCAL_MACHINE: read, or set */
void *driver_open(const char *name);            /* driver.c */
void driver_close(void *p);
void *cd_open(int drive);                       /* \\.\F: */
u32 cd_seek(void *v, u32 at);
u32 cd_readfile(void *v, void *to, u32 n, u32 *got);
u32 cd_ioctl(void *v, u32 code, u8 *in, u32 nin, u8 *out, u32 nout, u32 *got);
u32 driver_ioctl(void *p, u32 code, void *in, u32 nin, void *out, u32 nout, u32 *got);
const char *win_env(const char *name);          /* kernel32.c */
u32 proc_addr(struct module *m, const char *name);      /* a name, or a number below 65536 */
struct module *module_at(u32 addr);
int find_module_(const char *name);             /* is it loaded? */
extern char cmdline[512];
extern int tracing, cdlog;                     /* C:\\WINTRACE is there: every call; C:\\WINCDLOG: what the CD drive is asked */
int sees_nt(u32 caller);                        /* does this code? */
extern int is_nt;                               /* this program sees Windows 2000, not 98 */

/* Handles: a number, a kind, and what it stands for */
enum { H_FREE, H_FILE, H_FIND, H_MUTEX, H_EVENT, H_THREAD, H_PROCESS, H_KEY, H_CONSOLE, H_MAPPING, H_DEVICE, H_SERVICE, H_RAWCD, H_SEMAPHORE };
struct handle { int kind; int fd; void *p; u32 a, b; };
HANDLE handle_new(int kind, int fd, void *p);
struct handle *handle_get(HANDLE h, int kind);  /* NULL (and the error): not one of those */

int handle_ready(HANDLE h);                     /* what WaitForSingleObject waits for has happened */
/* threads.c */
extern int nthreads;
void relax(u32 ms);                             /* in a loop that waits: let others run */
void busy(void);                                /* the wait is over */
void strands_turn(void);
int strand_over(void *t, u32 *code);
u32 strand_pause(HANDLE h, int more);
W HANDLE CreateThread(void *sec, u32 size, u32 entry, u32 arg, u32 how, u32 *id);
void win_exit(int code) __attribute__((noreturn));
void trouble(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));     /* can't go on */
void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));                  /* for the log */
u32 ticks(void);                                /* milliseconds */
int callw(u32 fn, int n, ...);                  /* a stdcall function of the program with n words */
int run_program(const char *f, const char *args, const char *dir, u32 *process);  /* kernel32.c */
const u8 *resource(u32 inst, u32 type, const char *name, u32 *size);       /* user32.c; a type with a name: its address */
char roomy_drive(void);                         /* kernel32.c */
int list_folders(const char *path, char **names);        /* kernel32.c: 128 bytes each */
#endif
