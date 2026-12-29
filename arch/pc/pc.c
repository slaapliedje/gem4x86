/* PC back end: Multiboot info, VGA text surface for the VT52 console, PS/2
 * keyboard, COM1 as AUX, LPT1 as PRN, kernel log on the QEMU debug port 0xE9.
 * The console is on the framebuffer (fb.c, fbcon.c) when there is one. */
#include <tos/disk.h>
#include <tos/arch.h>
#include <tos/console.h>
#include <tos/bios.h>
#include "io.h"
#include "pci.h"
#include "net/net.h"
#include "usb/usb.h"
#include "cpu.h"
#include <tos/cookie.h>
#include <tos/vm86.h>
#include <tos/fb.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/panic.h>

bool pc_fb_init(ULONG mb_flags, const void *mb_fbinfo);

#define MB_BOOT_MAGIC 0x2BADB002u
#define COM1          0x3F8
#define LPT1          0x378
#define DEBUGCON      0xE9          /* QEMU -debugcon; harmless elsewhere */
#define DEBUG_EXIT    0xF4          /* QEMU -device isa-debug-exit,iobase=0xf4 */

struct mb_info {
	ULONG flags;
	ULONG mem_lower, mem_upper;
	ULONG boot_device;
	ULONG cmdline;
	ULONG mods_count, mods_addr;
	ULONG syms[4];
	ULONG mmap_length, mmap_addr;
};

struct __attribute__((packed)) mb_mmap {
	ULONG size;
	uint64_t base, len;
	ULONG type;                         /* 1 = usable RAM */
};

struct mb_mod {
	ULONG start, end, string, reserved;
};

static char cmdline[352];
extern const char boot_words[];         /* vesablob.S */
char remote_key[33];                     /* arch/pc/net/net.c */
static ULONG mem_upper_kb;
static bool console_up;
extern ULONG trap2_user;                /* kernel/bios.c */
static const struct mb_info *mbi_saved;

LONG pc_cpu_cookie(void);

void pc_irq_unmask(int irq);
extern void (*pc_irq_handler[16])(void);

/* ---- COM1: the AUX device ---------------------------------------------------- */
static UWORD aux_port = COM1;           /* 0: none, or a mouse has the only one */

static void serial_init(void)
{
	outb(COM1 + 1, 0x00);       /* no interrupts (B1 polls) */
	outb(COM1 + 3, 0x80);       /* DLAB */
	outb(COM1 + 0, 0x0C);       /* 9600 baud, the Atari default (Rsconf) */
	outb(COM1 + 1, 0x00);
	outb(COM1 + 3, 0x03);       /* 8N1 */
	outb(COM1 + 2, 0xC7);       /* FIFO */
	outb(COM1 + 4, 0x03);       /* DTR, RTS */
	/* No port there (a MacBook) reads as FF everywhere, "a character is waiting" too:
	 * GEMDOS, which empties AUX at its start, never got to the end of that. */
	if (inb(COM1 + 3) != 0x03 || inb(COM1 + 5) == 0xFF)
		aux_port = 0;
}

static LONG aux_instat(void) { return aux_port && (inb(aux_port + 5) & 0x01) ? -1 : 0; }
static LONG aux_outstat(void) { return !aux_port || (inb(aux_port + 5) & 0x20) ? -1 : 0; }
static LONG aux_in(void)
{
	while (!aux_instat())
		arch_idle();
	return inb(aux_port);
}
static void aux_out(int c)
{
	while (!aux_outstat())
		;
	if (aux_port)
		outb(aux_port, (UBYTE)c);
}

/* ---- LPT1: the PRN device ---------------------------------------------------- */
static LONG prn_outstat(void) { return (inb(LPT1 + 1) & 0x80) ? -1 : 0; }   /* /BUSY */
static void prn_out(int c)
{
	static bool dead;                       /* it kept us waiting: not again, until it is ready */
	ULONG t0 = sv.hz_200;
	while (!prn_outstat())
		if (dead || sv.hz_200 - t0 > 30 * 200) {        /* 30 s, as the Atari printer timeout */
			dead = true;
			return;
		}
	dead = false;
	outb(LPT1, (UBYTE)c);
	UBYTE ctl = inb(LPT1 + 2);
	outb(LPT1 + 2, ctl | 1);            /* strobe */
	outb(LPT1 + 2, ctl & (UBYTE)~1);
}

/* ---- VGA text surface ------------------------------------------------------- */
static volatile UWORD *const vga = (volatile UWORD *)0xB8000;
#define VGA_W 80
#define VGA_H 25

/* Atari default palette (0 white .. 15 black) to the nearest VGA colour. */
static const UBYTE atari2vga[16] = { 15, 4, 2, 6, 1, 5, 3, 7, 8, 12, 10, 14, 9, 13, 11, 0 };
static int cur_x = -1, cur_y;

static void vga_draw(int x, int y, UBYTE ch, UBYTE fg, UBYTE bg)
{
	UWORD attr = (UWORD)(atari2vga[bg & 15] << 4 | atari2vga[fg & 15]);
	vga[y * VGA_W + x] = (UWORD)(attr << 8 | ch);
}

static void cell_invert(int x, int y)
{
	UWORD v = vga[y * VGA_W + x];
	UWORD a = (UWORD)(v >> 8);
	a = (UWORD)(((a & 0x0F) << 4) | ((a >> 4) & 0x0F));
	vga[y * VGA_W + x] = (UWORD)(a << 8 | (v & 0xFF));
}

/* A software cursor, as TOS's neg_cell: the cell's colours swapped. */
static void vga_cursor(int x, int y, bool visible)
{
	if (cur_x >= 0) {
		cell_invert(cur_x, cur_y);
		cur_x = -1;
	}
	if (visible) {
		cell_invert(x, y);
		cur_x = x;
		cur_y = y;
	}
}

static bool vga_scroll(int top, int bot, int dir)
{
	if (cur_x >= 0)                         /* never move an inverted cell */
		vga_cursor(0, 0, false);
	if (dir > 0) {
		for (int i = top * VGA_W; i < bot * VGA_W; i++)
			vga[i] = vga[i + VGA_W];
	} else {
		for (int i = (bot + 1) * VGA_W - 1; i >= (top + 1) * VGA_W; i--)
			vga[i] = vga[i - VGA_W];
	}
	return true;
}

static void vga_init(void)
{
	outb(0x3D4, 0x0A);                      /* hardware cursor off */
	outb(0x3D5, 0x20);
	(void)inb(0x3DA);                       /* attribute controller: */
	outb(0x3C0, 0x30);                      /* mode control, keep PAS */
	UBYTE mode = inb(0x3C1);
	outb(0x3C0, mode & (UBYTE)~0x08);       /* blink off: 16 background colours */
	outb(0x3C0, 0x20);
}

static const struct textsurf vga_surf = {
	.cols = VGA_W, .rows = VGA_H,
	.draw = vga_draw, .cursor = vga_cursor, .scroll = vga_scroll,
};

/* ---- PS/2 keyboard: set-1 scancodes to IKBD codes ----------------------------
 * The main block matches the IKBD. The keypad moves to the Atari keypad codes,
 * the E0 keys take their Atari places, and the keys a PC lacks are placed:
 * Page Up = Help, Page Down = Undo (F12 and F11 too), Num Lock = keypad (,
 * Scroll Lock = keypad ), the ISO key next to left Shift = 0x60. */
static const UBYTE set1_plain[0x74] = {
	[0x01 ... 0x36] = 0xFF,                 /* identity, filled in below */
	[0x37] = 0x66,                          /* keypad * */
	[0x38 ... 0x44] = 0xFF,
	[0x45] = 0x63, [0x46] = 0x64,           /* Num Lock, Scroll Lock */
	[0x47] = 0x67, [0x48] = 0x68, [0x49] = 0x69, [0x4A] = 0x4A,
	[0x4B] = 0x6A, [0x4C] = 0x6B, [0x4D] = 0x6C, [0x4E] = 0x4E,
	[0x4F] = 0x6D, [0x50] = 0x6E, [0x51] = 0x6F, [0x52] = 0x70, [0x53] = 0x71,
	[0x56] = 0x60, [0x57] = 0x61, [0x58] = 0x62,
	[0x73] = 0x73,                          /* Brazil's beside the right Shift */
};

static UBYTE set1_e0(UBYTE c)
{
	switch (c) {
	case 0x1C: return 0x72;                 /* keypad Enter */
	case 0x1D: return 0x1D;                 /* right Ctrl */
	case 0x35: return 0x65;                 /* keypad / */
	case 0x38: return 0x74;                 /* right Alt: AltGr, or an Alt (kernel/kbd.c) */
	case 0x47: return 0x47;                 /* Home = Clr/Home */
	case 0x48: return 0x48;
	case 0x4B: return 0x4B;
	case 0x4D: return 0x4D;
	case 0x50: return 0x50;
	case 0x52: return 0x52;                 /* Insert */
	case 0x53: return 0x53;                 /* Delete */
	case 0x49: return 0x62;                 /* Page Up = Help */
	case 0x51: return 0x61;                 /* Page Down = Undo */
	case 0x4F: return 0x4F;                 /* End: what Ataris with PC keyboards call it */
	default: return 0;                      /* fake shifts, Windows keys */
	}
}

static UBYTE kb_prefix;                     /* 0, 0xE0, or a count for 0xE1 */
static UBYTE kb_down[16];                   /* IKBD codes held: drops PS/2 typematic */

static void pc_code(UBYTE at, bool brk);
bool raw_key(UBYTE code, bool e0, bool released);       /* vmio.c: a DOS program has the keyboard */
void pc_keys_up(void);
void pc_keys_up(void)
{
	for (int c = 0; c < 128; c++)
		if (kb_down[c >> 3] & 1u << (c & 7)) {
			kb_down[c >> 3] &= (UBYTE)~(1u << (c & 7));
			kbd_scancode((UBYTE)c | 0x80);
		}
}

/* the same for a USB keyboard (arch/pc/usb) */
void pc_key(UBYTE code, bool e0, bool released)
{
	if (raw_key(code, e0, released))
		return;
	UBYTE at = e0 ? set1_e0(code) : code < sizeof set1_plain ? set1_plain[code] : 0;
	pc_code(at == 0xFF ? code : at, released);
}

static void ps2_irq(void)
{
	UBYTE c = inb(0x60);
	if (c == 0xE0) {
		kb_prefix = 0xE0;
		return;
	}
	if (c == 0xE1) {                        /* Pause: E1 1D 45 E1 9D C5, ignored */
		kb_prefix = 5;
		return;
	}
	if (kb_prefix && kb_prefix != 0xE0) {
		kb_prefix--;
		return;
	}
	bool brk = c & 0x80;
	UBYTE code = c & 0x7F, at;
	if (raw_key(code, kb_prefix == 0xE0, brk)) {
		kb_prefix = 0;
		return;
	}
	if (kb_prefix == 0xE0) {
		kb_prefix = 0;
		at = set1_e0(code);
	} else {
		at = code < sizeof set1_plain ? set1_plain[code] : 0;
		if (at == 0xFF)
			at = code;
	}
	pc_code(at, brk);
}

/* An IKBD code went down or up. Repeats of one that is down are dropped. */
static void pc_code(UBYTE at, bool brk)
{
	if (!at)
		return;
	UBYTE bit = (UBYTE)(1u << (at & 7));
	if (brk) {
		kb_down[at >> 3] &= (UBYTE)~bit;
		kbd_scancode(at | 0x80);
	} else if (!(kb_down[at >> 3] & bit)) {
		kb_down[at >> 3] |= bit;
		kbd_scancode(at);
	}
}

/* ---- PS/2 mouse: 3-byte packets to IKBD relative packets ------------------ */
static bool kbc_wait_write(void)
{
	for (int i = 0; i < 100000; i++)
		if (!(inb(0x64) & 2))
			return true;
	return false;
}

static int kbc_read(void)                   /* -1 on timeout */
{
	for (int i = 0; i < 100000; i++)
		if (inb(0x64) & 1)
			return inb(0x60);
	return -1;
}

static bool aux_cmd(UBYTE c)                /* to the mouse; true on ACK */
{
	if (!kbc_wait_write())
		return false;
	outb(0x64, 0xD4);
	if (!kbc_wait_write())
		return false;
	outb(0x60, c);
	return kbc_read() == 0xFA;
}

static UBYTE ms_pkt[4];
static int ms_n, ms_len = 3;             /* 4 with a wheel */
void bios_wheel(int right, int down);       /* kernel/kbd.c */

static void ps2_mouse_irq(void)
{
	UBYTE c = inb(0x60);
	if (ms_n == 0 && (!(c & 0x08) || c == 0xFA))
		return;                             /* resync: bit 3 is set in byte 0; a late ACK */
	ms_pkt[ms_n++] = c;
	if (ms_n < ms_len)
		return;
	ms_n = 0;
	UBYTE b = ms_pkt[0];
	if (b & 0xC0)
		return;                             /* overflow: drop it */
	int dx = ms_pkt[1] - ((b << 4) & 0x100);
	int dy = ms_pkt[2] - ((b << 3) & 0x100);
	if (ms_len == 4)                        /* up is negative */
		for (int z = (signed char)ms_pkt[3], n = 0; z && n < 4; z += z < 0 ? 1 : -1, n++)
			bios_wheel(0, z);
	/* PS/2: bit 0 left, bit 1 right, y up. IKBD: bit 1 left, bit 0 right, y down. */
	bios_mouse((b & 1) << 1 | (b >> 1 & 1), dx, -dy);
}

static void ps2_mouse_init(void)
{
	if (!kbc_wait_write())
		return;
	outb(0x64, 0xA8);                       /* enable the aux port */
	if (!kbc_wait_write())
		return;
	outb(0x64, 0x20);                       /* read the controller byte */
	int cfg = kbc_read();
	if (cfg < 0)
		return;
	cfg = (cfg | 0x02) & ~0x20;             /* IRQ 12 on, aux clock on */
	if (!kbc_wait_write())
		return;
	outb(0x64, 0x60);
	if (!kbc_wait_write())
		return;
	outb(0x60, (UBYTE)cfg);
	if (!aux_cmd(0xF6))                     /* defaults */
		return;
	/* A mouse with a wheel shows it after these three sample rates, by a new number. */
	static const UBYTE knock[] = { 200, 100, 80 };
	bool ok = true;
	for (int i = 0; i < 3; i++)
		ok = ok && aux_cmd(0xF3) && aux_cmd(knock[i]);
	if (ok && aux_cmd(0xF2) && kbc_read() == 3)
		ms_len = 4;
	(void)(aux_cmd(0xF3) && aux_cmd(100));  /* as after the defaults */
	if (!aux_cmd(0xF4))                     /* report */
		return;
	pc_irq_handler[12] = ps2_mouse_irq;
	pc_irq_unmask(12);
}

static void ps2_init(void)
{
	for (int i = 0; i < 64 && (inb(0x64) & 1); i++)
		(void)inb(0x60);                    /* flush */
	ps2_mouse_init();
	for (int i = 0; i < 64 && (inb(0x64) & 1); i++)
		(void)inb(0x60);
	pc_irq_handler[1] = ps2_irq;
	pc_irq_unmask(1);
}

/* ---- the arch seam --------------------------------------------------------- */
/* Boot word "serlog": the console goes to COM1 as well, 115200 baud, for PCs
 * whose screen shows nothing. (A program's Rsconf or AUX output still works.) */
static bool serlog;
static void ser_putc(int c)
{
	for (int i = 0; i < 100000 && !aux_outstat(); i++)
		;
	outb(COM1, (UBYTE)c);
}

UBYTE log_ring[32768];                  /* the console's last 32 KB, for the report and the remote link */
volatile ULONG log_count;

void arch_logc(int c)
{
	log_ring[log_count++ % sizeof log_ring] = (UBYTE)c;
	outb(DEBUGCON, (UBYTE)c);
	if (serlog)
		ser_putc(c);
}

void arch_putc(int c)
{
	log_ring[log_count++ % sizeof log_ring] = (UBYTE)c;
	outb(DEBUGCON, (UBYTE)c);
	if (serlog) {
		if (c == '\n')
			ser_putc('\r');
		ser_putc(c);
	}
	if (console_up && !trap2_user) {        /* an AES of its own (XGEM) has the screen: the log only */
		if (c == '\n')
			vt52_putc('\r');
		vt52_putc(c);
	}
}

extern bool start_watch;                /* main.c */

/* Started by EFI (boot word "efi"): the interrupts of the old controllers and the old timer,
 * which are what we use, have to be let through again. Before paging. */
void pc_cpuid(ULONG leaf, ULONG sub, ULONG *r);   /* cpu.c */
static void after_efi(void)
{
	ULONG lo = 0, hi = 0, r[4];
#ifndef __x86_64__                              /* (the long mode has set these registers up already) */
	ULONG c;
	__asm__ volatile("mov %%cr0, %0" : "=r"(c));
	__asm__ volatile("mov %0, %%cr0" : : "r"(c & ~0x10000u));       /* WP off: see mmu.c */
	__asm__ volatile("mov %%cr4, %0" : "=r"(c));
	__asm__ volatile("mov %0, %%cr4" : : "r"(c & 0x640));           /* only machine checks and SSE */
#endif
	pc_cpuid(1, 0, r);
	if (r[3] & 1u << 9)
		__asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0x1B));
	if (lo & 1u << 11) {
		volatile ULONG *apic = (volatile ULONG *)(uintptr_t)(lo & 0xFFFFF000u);
		apic[0xF0 / 4] = 0x1FF;         /* on */
		apic[0x80 / 4] = 0;             /* everything is let through */
		apic[0x320 / 4] = 0x10000;      /* its own timer: off */
		apic[0x350 / 4] = 0x700;        /* LINT0: the 8259s */
		apic[0x360 / 4] = 0x400;        /* LINT1: NMI */
		for (int i = 0; i < 16; i++)    /* what may be left in service */
			apic[0xB0 / 4] = 0;
	}
	volatile ULONG *hpet = (volatile ULONG *)(uintptr_t)0xFED00000u;
	if (hpet[0] != 0xFFFFFFFFu && hpet[0] && hpet[0] & 1u << 15)
		hpet[4] &= ~3u;                 /* it stands in for the old timer no more */
}

void arch_init(void)
{
	serial_init();
	if (cmdline_has("serlog")) {
		outb(COM1 + 3, 0x83);
		outb(COM1 + 0, 0x01);
		outb(COM1 + 1, 0x00);
		outb(COM1 + 3, 0x03);
		serlog = true;
	}
	start_watch = cmdline_has("watch");
	if (cmdline_has("efi"))
		after_efi();
	cpu_init();
	bdev[DEV_AUX] = (struct chardev){ aux_instat, aux_in, aux_outstat, aux_out };
	bdev[DEV_PRN].outstat = prn_outstat;
	bdev[DEV_PRN].out = prn_out;
	/* The framebuffer if there is one (boot word "vga" keeps the text screen). */
	if (!cmdline_has("vga") && pc_fb_init(mbi_saved ? mbi_saved->flags : 0,
					      mbi_saved ? (const char *)mbi_saved + 88 : NULL)) {
		vt52_init(fbcon_init());
	} else {
		vga_init();
		vt52_init(&vga_surf);
	}
	vt52_putc(27);
	vt52_putc('E');
	console_up = true;
	if (fb.base)
		kprintf("fb: %dx%dx%d at %08lx, %d bytes a line\n", fb.width, fb.height, fb.bpp, (ULONG)(uintptr_t)fb.base, fb.pitch);
}

void arch_irq_on(void)
{
	ps2_init();
	cpu_irq_on();
}

void idle_halt(void);                   /* sensors.c */
void sensors_init(void);
void arch_idle(void)
{
	disk_quiet();
	idle_halt();
}

ULONG arch_irq_save(void)
{
#ifdef __x86_64__
	uint64_t f;
	__asm__ volatile("pushfq; popq %0; cli" : "=r"(f) : : "memory");
	return (ULONG)f;
#else
	ULONG f;
	__asm__ volatile("pushfl; popl %0; cli" : "=r"(f) : : "memory");
	return f;
#endif
}

void arch_irq_restore(ULONG f)
{
	if (f & 0x200)
		__asm__ volatile("sti" : : : "memory");
}

const char *arch_name(void) { return "pc"; }
const char *arch_cmdline(void) { return cmdline; }

/* The memory below 640 KB: TOS has no other use for it, and any device can
 * reach it. Shared memory for the USB controllers comes from here. */
static ULONG low_next = 0x20000, low_end;

static void low_init(void)
{
	const struct mb_info *mbi = mbi_saved;
	if (!mbi)
		return;
	if (mbi->flags & (1u << 6)) {
		ULONG p = mbi->mmap_addr, end = mbi->mmap_addr + mbi->mmap_length;
		while (p < end) {
			const struct mb_mmap *e = (const struct mb_mmap *)(uintptr_t)p;
			if (e->type == 1 && e->base <= low_next && e->base + e->len > low_next && e->base + e->len <= 0xA0000)
				low_end = (ULONG)(e->base + e->len) & ~0xFFFu;
			p += e->size + 4;
		}
	} else if (mbi->flags & 1)
		low_end = mbi->mem_lower * 1024 & ~0xFFFu;
}

void *dma_alloc(ULONG bytes)
{
	bytes = (bytes + 0xFFF) & ~0xFFFu;
	if (low_next + bytes > low_end)
		return NULL;
	void *p = (void *)(uintptr_t)low_next;
	low_next += bytes;
	memset(p, 0, bytes);
	return p;
}

/* the BIOS's memory map, for the report: the n-th piece */
bool pc_memory(int n, uint64_t *base, uint64_t *len, ULONG *type);
bool pc_memory(int n, uint64_t *base, uint64_t *len, ULONG *type)
{
	const struct mb_info *mbi = mbi_saved;
	if (!mbi || !(mbi->flags & (1u << 6)))
		return false;
	for (ULONG p = mbi->mmap_addr; p < mbi->mmap_addr + mbi->mmap_length; n--) {
		const struct mb_mmap *e = (const struct mb_mmap *)(uintptr_t)p;
		if (!n) {
			*base = e->base;
			*len = e->len;
			*type = e->type;
			return true;
		}
		p += e->size + 4;
	}
	return false;
}

void *net_memory, *snap_memory;
extern char __kernel_end[], __blobs[];
extern unsigned long blob_move;         /* kernel/main.c */
void mmu_window(ULONG end);

/* The kernel's larger memory: behind its image, and behind the window at 4 MB
 * that Windows programs want (tos/vm86.h), which its image has to end below. */
#define BIG_MEMORY 0x150000u
static ULONG big_next, big_end;
void *arch_big(ULONG bytes)
{
	void *p = (void *)(uintptr_t)big_next;
	bytes = (bytes + 0xFFF) & ~0xFFFu;
	if (bytes > big_end - big_next)
		kpanic("no room for the kernel's %lu bytes", bytes);
	big_next += bytes;
	memset(p, 0, bytes);
	return p;
}
void mmu_init(ULONG *top);              /* arch/pc/mmu.c */
void mmu_open_init(ULONG bot, ULONG top);

/* The TPA is the usable RAM region that holds the kernel (it starts at 1 MB),
 * from the end of the kernel and any boot modules to the region's end, kept
 * below 2 GB (see README: addresses are positive LONGs). Without a memory map, mem_upper gives the same region. */
void arch_memory(void)
{
	ULONG bot = (ULONG)(uintptr_t)__kernel_end;
	uint64_t top = 0x100000u + (uint64_t)mem_upper_kb * 1024;
	const struct mb_info *mbi = mbi_saved;

	if (mbi && (mbi->flags & (1u << 3))) {
		const struct mb_mod *m = (const struct mb_mod *)(uintptr_t)mbi->mods_addr;
		for (ULONG i = 0; i < mbi->mods_count; i++)
			if (m[i].end > bot)
				bot = m[i].end;
	}
	if (mbi && (mbi->flags & (1u << 6))) {
		ULONG p = mbi->mmap_addr, end = mbi->mmap_addr + mbi->mmap_length;
		while (p < end) {
			const struct mb_mmap *e = (const struct mb_mmap *)(uintptr_t)p;
			if (e->type == 1 && e->base <= 0x100000u && e->base + e->len > 0x100000u)
				top = e->base + e->len;
			p += e->size + 4;
		}
		/* EFI leaves memory in pieces: the largest one behind the kernel. What is between is not used. */
		uint64_t from = bot, a, l, most = top > bot ? top - bot : 0;
		ULONG type;
		for (int i = 0; pc_memory(i, &a, &l, &type); i++) {
			uint64_t e = a + l, a2, l2;
			if (type != 1)
				continue;
			for (int k = 0; pc_memory(k, &a2, &l2, &type); k++)     /* with what follows on it */
				if (type == 1 && a2 == e) {
					e += l2;
					k = -1;
				}
			if (e > 0x80000000u)
				e = 0x80000000u;
			a = (a + 0xFFF) & ~(uint64_t)0xFFF;
			if (a < bot)
				a = bot;
			if (e > a && e - a > most) {
				most = e - a;
				from = a;
				top = e;
			}
		}
		bot = (ULONG)from;
	}
	if (top > 0x80000000u)              /* TOS addresses must be positive LONGs */
		top = 0x80000000u;
	/* 256 MB are TOS's: the addresses above are for Windows programs, which want to be there (X_VMAP) */
	if (top > 0x10000000u && bot < 0x8000000u && !cmdline_has("allram"))
		top = 0x10000000u;
	ULONG t = (ULONG)top & ~0xFFFu;
	mmu_init(&t);                       /* takes its page tables off the top */
	low_init();
	bot = (bot + 0xFFFu) & ~0xFFFu;
	/* The runners' programs are the kernel's end; behind the window they are not in its way */
	ULONG blobs = (ULONG)(uintptr_t)__blobs, kend = ((ULONG)(uintptr_t)__kernel_end + 0xFFFu) & ~0xFFFu;
	bool tail = bot == kend && blobs <= VWIN && kend <= VWIN_END;
	if ((bot <= VWIN || tail) && t >= 0x2000000u) {         /* 32 MB: enough to leave it out */
		/* (4 MB; 12 where there is plenty: some programs of the time are larger than 4) */
		ULONG end = t >= 0x8000000u ? 0x1000000u : VWIN_END;
		if (tail) {
			memcpy((void *)(uintptr_t)end, __blobs, kend - blobs);
			blob_move = end - blobs;
		}
		mmu_window(end);
		bot = end + (tail ? kend - blobs : 0);
	}
	big_next = bot;
	big_end = bot += BIG_MEMORY;
	if ((remote_key[0] || cmdline_has("net")) && t > bot + 0x600000u) {      /* the network's (inet.c) */
		net_memory = (void *)(uintptr_t)bot;
		bot += NET_MEMORY;
		if (remote_key[0] && t > 0x6000000u) {  /* a picture of a game's screen, for the remote link */
			snap_memory = (void *)(uintptr_t)bot;
			bot += 0x180000u;
		}
	}
	sv.membot = bot;
	sv.memtop = t;
	sv.phystop = sv.memtop;
#ifndef __x86_64__
	mmu_open_init(sv.membot, sv.memtop);
#endif
}

void snd_init(void);                    /* arch/pc/snd/snd.c */
void usb_disks(void);                   /* arch/pc/usb/storage.c */
void ata_init(void);
void fdc_init(void);                    /* arch/pc/fdc.c */
void ahci_init(void);
void net_init(void);                    /* arch/pc/net/net.c */
UWORD sermouse_init(UWORD not, bool *have2);    /* arch/pc/sermouse.c */
void k6_switches(ULONG ram);            /* arch/pc/wc.c */
void fb_combine(void);                  /* arch/pc/wc.c */
void tdfx_init(void);                   /* arch/pc/tdfx.c */
void fb_memory(void);                   /* arch/pc/fb.c */
void arch_disks(void)
{
	bool com2;
	fb_memory();
	sensors_init();
	tdfx_init();
	fb_combine();
	k6_switches(sv.phystop);
	if (!cmdline_has("nosermouse") && sermouse_init(serlog ? COM1 : 0, &com2) == COM1)
		aux_port = com2 ? 0x2F8 : 0;
	usb_init();
	snd_init();
	fdc_init();
	ata_init();
	ahci_init();
	usb_disks();
	net_init();
}

void pci_init(void);
void pci_cookie(void);
void arch_cookies(void)
{
	pci_init();
	pci_cookie();
	cookie_add(COOKIE('_', 'M', 'C', 'H'), MCH_PC);
	cookie_add(COOKIE('_', 'X', '8', '6'), pc_cpu_cookie());
}

void net_halted(void);
_Noreturn void arch_halt(void)
{
	__asm__ volatile("cli");
	net_halted();                           /* the remote link still answers */
	for (;;)
		__asm__ volatile("hlt");
}

_Noreturn void arch_exit(int code)
{
	/* QEMU exits with status (code << 1) | 1; on real hardware this is a no-op. */
	outb(DEBUG_EXIT, (UBYTE)code);
	arch_halt();
}

_Noreturn void arch_reboot(bool cold)
{
	(void)cold;                             /* B1: the same on a PC */
	disk_flush_now();
	__asm__ volatile("cli");
	if (inb(0x64) != 0xFF) {                /* (a Mac has none) */
		for (int i = 0; i < 100000 && (inb(0x64) & 2); i++)
			;
		outb(0x64, 0xFE);               /* 8042 pulses the reset line */
		for (int i = 0; i < 50000; i++)
			(void)inb(0x61);
	}
	if (pci_count()) {                      /* the chipset's own way; what the MacBooks of 2009 need (Linux has them on a list) */
		UBYTE v = inb(0xCF9) & (UBYTE)~0x0E;
		outb(0xCF9, v | 2);
		for (int i = 0; i < 50; i++)
			(void)inb(0x61);
		outb(0xCF9, v | 0x0E);
		for (int i = 0; i < 50000; i++)
			(void)inb(0x61);
	}
	static const struct { UWORD limit; uint64_t base; } __attribute__((packed)) none = { 0, 0 };
	__asm__ volatile("lidt %0; int $3" : : "m"(none));   /* else triple fault */
	arch_halt();
}

extern char __bss_start[], __bss_end[];
void kmain(void);

void pc_entry(ULONG magic, const struct mb_info *mbi);
void pc_entry(ULONG magic, const struct mb_info *mbi)
{
	for (char *p = __bss_start; p < __bss_end; p++)
		*p = 0;
	if (magic == MB_BOOT_MAGIC) {
		/* the loader's information may lie where programs will: a copy, with its memory map */
		static union { struct mb_info i; ULONG all[30]; } own;  /* (with the screen's, at 88) */
		static ULONG map[2048];
		for (int i = 0; i < 30; i++)
			own.all[i] = ((const ULONG *)(const void *)mbi)[i];
		if (own.i.flags & (1u << 6)) {
			ULONG n = own.i.mmap_length < sizeof map ? own.i.mmap_length : sizeof map;
			const UBYTE *f = (const UBYTE *)(uintptr_t)own.i.mmap_addr;
			for (ULONG i = 0; i < n; i++)
				((UBYTE *)map)[i] = f[i];
			own.i.mmap_addr = (ULONG)(uintptr_t)map;
			own.i.mmap_length = n;
		}
		mbi_saved = mbi = &own.i;
		if (mbi->flags & (1u << 0))
			mem_upper_kb = mbi->mem_upper;
		if ((mbi->flags & (1u << 2)) && mbi->cmdline) {
			const char *c = (const char *)(uintptr_t)mbi->cmdline;
			for (size_t i = 0; i < sizeof cmdline - 1 && c[i]; i++)
				cmdline[i] = c[i];
			size_t at = strlen(cmdline);
			for (const char *w = boot_words + 8; *w && at < sizeof cmdline - 1; )
				cmdline[at++] = *w++;
			/* the remote link's key: not for the screen, the log and the report */
			for (char *k = cmdline; *k; k++)
				if (!memcmp(k, "remote=", 7))
					for (int i = 0; i < 32 && k[7 + i] && k[7 + i] != ' '; i++) {
						remote_key[i] = k[7 + i];
						k[7 + i] = '*';
					}
		}
	}
	kmain();
}
