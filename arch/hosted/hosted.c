/* Hosted back end: the core as a 32-bit Linux process, for gdb, ASan and UBSan.
 * Its screen is a framebuffer in memory, dumped to a file for the tests. */
#define _GNU_SOURCE
#include <tos/arch.h>
#include <tos/bios.h>
#include <tos/console.h>
#include <tos/gemdos.h>
#include <unistd.h>
#include <signal.h>
#include <ucontext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <sys/mman.h>
#include <tos/cookie.h>
#include <tos/disk.h>
#include <tos/fb.h>

static char cmdline[256];

void kmain(void);

/* The framebuffer is a block of memory ("fb=WxHxD", default 640x480x8).
 * Boot word "fbdump=FILE" writes it out as a PPM when the process ends.
 * (A window for it comes later.) */
static UBYTE pal[256][3];

void arch_fb_setpal(int reg, UBYTE r, UBYTE g, UBYTE b)
{
	pal[reg & 255][0] = r, pal[reg & 255][1] = g, pal[reg & 255][2] = b;
}

static void fb_dump(void)
{
	const char *p = strstr(cmdline, "fbdump=");
	if (!p || !fb.base)
		return;
	char path[200];
	size_t n = strcspn(p + 7, " ");
	if (n >= sizeof path)
		return;
	memcpy(path, p + 7, n);
	path[n] = 0;
	FILE *f = fopen(path, "wb");
	if (!f) {
		perror(path);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
	for (int y = 0; y < fb.height; y++)
		for (int x = 0; x < fb.width; x++) {
			const UBYTE *q = fb.base + (size_t)y * (size_t)fb.pitch;
			UBYTE rgb[3];
			if (fb.bpp == 8) {
				memcpy(rgb, pal[q[x]], 3);
			} else if (fb.bpp == 16) {
				UWORD v = ((const UWORD *)(const void *)q)[x];
				rgb[0] = (UBYTE)((v >> 11) << 3), rgb[1] = (UBYTE)(((v >> 5) & 63) << 2), rgb[2] = (UBYTE)((v & 31) << 3);
			} else {
				ULONG v = ((const ULONG *)(const void *)q)[x];
				rgb[0] = (UBYTE)(v >> 16), rgb[1] = (UBYTE)(v >> 8), rgb[2] = (UBYTE)v;
			}
			fwrite(rgb, 3, 1, f);
		}
	fclose(f);
}

/*
 * A program's TOS trap (int 0x81/0x82/0x8D/0x8E) faults in a Linux process.
 * Turn it into a call: push the address after the int instruction and go to
 * the matching entry, which then sees the same stack as on the PC plus one
 * return address.
 */
extern void gd_int81(void), h_int82(void), h_int8d(void), h_int8e(void);

static void trap_segv(int sig, siginfo_t *si, void *ctx)
{
	(void)sig; (void)si;
	ucontext_t *uc = ctx;
	greg_t *g = uc->uc_mcontext.gregs;
	const UBYTE *ip = (const UBYTE *)(uintptr_t)(ULONG)g[REG_EIP];
	void (*to)(void) = NULL;
	if (ip[0] == 0xCD) {
		switch (ip[1]) {
		case TRAP_GEMDOS: to = gd_int81; break;
		case TRAP_AES:    to = h_int82; break;
		case TRAP_BIOS:   to = h_int8d; break;
		case TRAP_XBIOS:  to = h_int8e; break;
		default: break;
		}
	}
	if (!to) {
		fprintf(stderr, "SIGSEGV at %08lx\n", (unsigned long)(ULONG)g[REG_EIP]);
		signal(SIGSEGV, SIG_DFL);
		return;                     /* faults again, without us */
	}
	ULONG *sp = (ULONG *)(uintptr_t)((ULONG)g[REG_ESP] - 4);
	*sp = (ULONG)g[REG_EIP] + 2;
	g[REG_ESP] = (greg_t)(uintptr_t)sp;
	g[REG_EIP] = (greg_t)(uintptr_t)to;
}

/* Let our SIGSEGV handler in (ASan installs its own otherwise). */
const char *__asan_default_options(void);
const char *__asan_default_options(void) { return "allow_user_segv_handler=1"; }

void arch_init(void)
{
	arch_fpu_init();
	setvbuf(stdout, NULL, _IONBF, 0);
	int w, h, bpp;
	if (!fb_parse_mode(&w, &h, &bpp))
		fprintf(stderr, "fb: bad fb= word, using 640x480x8\n");
	fb = (struct fb){ calloc((size_t)(w * h * bpp / 8), 1), w, h, w * bpp / 8, bpp };
	atexit(fb_dump);
	vt52_init(fbcon_init());
	struct sigaction sa = { 0 };
	sa.sa_sigaction = trap_segv;
	sa.sa_flags = SA_SIGINFO | SA_NODEFER;
	sigaction(SIGSEGV, &sa, NULL);
}

void arch_idle(void) { pause(); }
void arch_report(void) { }
void arch_work(void) { }
/* Hosted: no rings, every process runs as the kernel does. */
void arch_kstack(void *top) { (void)top; }
int arch_user_entry(ULONG entry) { (void)entry; return 0; }
/* FPU and SSE state per process: Linux keeps this thread's, but all our
 * processes share the thread and proc_switch moves between them behind its
 * back, so the switch saves and loads them as on the PC (user mode may). */
static unsigned char fpu_clean[ARCH_FPU_SIZE] __attribute__((aligned(16)));
void arch_fpu_init(void)
{
	unsigned int csr = 0x1F80;
	__asm__ volatile("fninit\n\tldmxcsr %1\n\tfxsave %0" : "=m"(fpu_clean) : "m"(csr));
}
bool arch_lowmem(void) { return false; }
void arch_fpu_new(void *area) { memcpy(area, fpu_clean, sizeof fpu_clean); }
void arch_fpu_switch(void *save, const void *load)
{
	__asm__ volatile("fxsave (%0)\n\tfxrstor (%1)" : : "r"(save), "r"(load) : "memory");
}
int arch_paging(void) { return 0; }
void arch_prot(ULONG a, ULONG len, int prot) { (void)a; (void)len; (void)prot; }
void arch_setmode(ULONG a, ULONG len, int mode) { (void)a; (void)len; (void)mode; }
int arch_getmode(ULONG a) { (void)a; return 0; }
int arch_view(int all) { (void)all; return 0; }
void arch_tlbflush(void) { }
void arch_code(const void *p, ULONG len) { (void)p; (void)len; }
_Noreturn void arch_reboot(bool cold) { printf("REBOOT (%s)\n", cold ? "cold" : "warm"); exit(3); }
void arch_putc(int c) { putchar(c); }
void arch_logc(int c) { putchar(c); }
const char *arch_name(void) { return "hosted"; }
const char *arch_cmdline(void) { return cmdline; }

/* The TPA is a block of this process's memory. */
#define HOSTED_TPA (16u << 20)
void *arch_big(ULONG bytes)
{
	static char mem[0x150000] __attribute__((aligned(4096)));
	static ULONG next;
	void *p = mem + next;
	next += (bytes + 0xFFF) & ~0xFFFu;
	if (next > sizeof mem)
		abort();
	return p;
}

void arch_memory(void)
{
	static void *tpa;
	/* Below 2 GB, where a 32-bit Linux process may put it: TOS treats a
	 * negative LONG as an error code, so no TOS address may have bit 31 set. */
	for (ULONG at = 0x10000000u; !tpa && at < 0x70000000u; at += 0x08000000u) {
		void *p = mmap((void *)(uintptr_t)at, HOSTED_TPA, PROT_READ | PROT_WRITE | PROT_EXEC,
			       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
		if (p != MAP_FAILED)
			tpa = p;
	}
	if (!tpa) {
		fprintf(stderr, "no room for the TPA below 2 GB\n");
		exit(4);
	}
	sv.membot = (ULONG)(uintptr_t)tpa;
	sv.memtop = sv.membot + HOSTED_TPA;
	sv.phystop = sv.memtop;
}

/* A disk image as unit hda: boot word "disk=<path>". */
static FILE *img;
static LONG img_read(struct blkdev *d, ULONG lba, UWORD n, void *buf)
{
	(void)d;
	if (fseek(img, (long)lba * 512, SEEK_SET) || fread(buf, 512, n, img) != n)
		return EREADF;
	return E_OK;
}
static LONG img_write(struct blkdev *d, ULONG lba, UWORD n, const void *buf)
{
	(void)d;
	if (fseek(img, (long)lba * 512, SEEK_SET) || fwrite(buf, 512, n, img) != n || fflush(img))
		return EWRITF;
	return E_OK;
}
static struct blkdev img_unit = { "hda", 0, img_read, img_write, NULL };

void arch_disks(void)
{
	const char *p = strstr(cmdline, "disk=");
	if (!p)
		return;
	char path[200];
	size_t n = strcspn(p + 5, " ");
	if (n >= sizeof path)
		return;
	memcpy(path, p + 5, n);
	path[n] = 0;
	if (!(img = fopen(path, "r+b"))) {
		perror(path);
		return;
	}
	fseek(img, 0, SEEK_END);
	img_unit.sectors = (ULONG)(ftell(img) / 512);
	disk_register(&img_unit);
}

void arch_cookies(void)
{
	cookie_add(COOKIE('_', 'M', 'C', 'H'), MCH_PC);
}

ULONG arch_gettime(void)
{
	time_t now = time(NULL);
	struct tm tm;
	localtime_r(&now, &tm);
	return (ULONG)(tm.tm_year - 80) << 25 | (ULONG)(tm.tm_mon + 1) << 21 | (ULONG)tm.tm_mday << 16 |
	       (ULONG)tm.tm_hour << 11 | (ULONG)tm.tm_min << 5 | (ULONG)(tm.tm_sec / 2);
}

void arch_settime(ULONG t) { (void)t; }   /* the host's clock is not ours to set */
_Noreturn void arch_exit(int code) { exit(code); }
_Noreturn void arch_halt(void) { exit(0); }

static void on_alarm(int sig)
{
	(void)sig;
	bios_tick();
	proc_timer();
}

/* The tick is SIGALRM: "interrupts off" blocks it. */
ULONG arch_irq_save(void)
{
	sigset_t set, old;
	sigemptyset(&set);
	sigaddset(&set, SIGALRM);
	sigprocmask(SIG_BLOCK, &set, &old);
	return sigismember(&old, SIGALRM) ? 0 : 1;
}

void arch_irq_restore(ULONG on)
{
	if (on) {
		sigset_t set;
		sigemptyset(&set);
		sigaddset(&set, SIGALRM);
		sigprocmask(SIG_UNBLOCK, &set, NULL);
	}
}

void arch_irq_on(void)
{
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_alarm;
	sa.sa_flags = SA_RESTART;
	sigaction(SIGALRM, &sa, NULL);
	struct itimerval it = { { 0, 5000 }, { 0, 5000 } };   /* 200 Hz */
	setitimer(ITIMER_REAL, &it, NULL);
}

int main(int argc, char **argv)
{
	for (int i = 1; i < argc; i++) {
		if (i > 1)
			strncat(cmdline, " ", sizeof cmdline - strlen(cmdline) - 1);
		strncat(cmdline, argv[i], sizeof cmdline - strlen(cmdline) - 1);
	}
	kmain();
	return 0;
}
