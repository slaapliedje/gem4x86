/* The PCI bus, by configuration mechanism 1 (ports CF8/CFC): what every PCI
 * PC from about 1994 on has, and PCI Express machines still answer.
 *
 * The devices are listed once at start-up, bridges followed. The PC's own
 * BIOS has given them their addresses and interrupts; nothing is moved here.
 *
 * Programs and drivers get the PCI BIOS the Hades, Milan and others have
 * (cookie _PCI). Its functions are native C ones here, for ring 0 (Supexec),
 * in the order of the jump table; the names are the specification's. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/cookie.h>
#include <tos/kprintf.h>
#include "io.h"
#include "cpu.h"
#include "pci.h"

#define MAXDEV 64

static struct pcidev devs[MAXDEV];
static int ndevs;

/* ---- configuration space --------------------------------------------------- */
static void address(int bus, int dev, int fn, int reg)
{
	outl(0xCF8, 0x80000000u | (ULONG)bus << 16 | (ULONG)dev << 11 | (ULONG)fn << 8 | (ULONG)(reg & 0xFC));
}

static ULONG raw_read(int bus, int dev, int fn, int reg)
{
	ULONG f = arch_irq_save();
	address(bus, dev, fn, reg);
	ULONG v = inl(0xCFC);
	arch_irq_restore(f);
	return v;
}

ULONG pci_read32(const struct pcidev *d, int reg) { return raw_read(d->bus, d->dev, d->fn, reg); }
UWORD pci_read16(const struct pcidev *d, int reg) { return (UWORD)(pci_read32(d, reg) >> (reg & 2) * 8); }
UBYTE pci_read8(const struct pcidev *d, int reg) { return (UBYTE)(pci_read32(d, reg) >> (reg & 3) * 8); }

void pci_write32(const struct pcidev *d, int reg, ULONG v)
{
	ULONG f = arch_irq_save();
	address(d->bus, d->dev, d->fn, reg);
	outl(0xCFC, v);
	arch_irq_restore(f);
}

void pci_write16(const struct pcidev *d, int reg, UWORD v)
{
	ULONG f = arch_irq_save();
	address(d->bus, d->dev, d->fn, reg);
	outw((UWORD)(0xCFC + (reg & 2)), v);
	arch_irq_restore(f);
}

void pci_write8(const struct pcidev *d, int reg, UBYTE v)
{
	ULONG f = arch_irq_save();
	address(d->bus, d->dev, d->fn, reg);
	outb((UWORD)(0xCFC + (reg & 3)), v);
	arch_irq_restore(f);
}

void pci_enable(const struct pcidev *d, UWORD cmd)
{
	pci_write16(d, PCI_COMMAND, (UWORD)(pci_read16(d, PCI_COMMAND) | cmd));
}

ULONG pci_bar(const struct pcidev *d, int n, bool *io, ULONG *size)
{
	int reg = 0x10 + 4 * n;
	ULONG v = pci_read32(d, reg);
	bool isio = v & 1;
	ULONG mask = isio ? ~3u : ~0xFu;
	if (io)
		*io = isio;
	if (!isio && (v & 6) == 4 && pci_read32(d, reg + 4))
		return 0;                           /* above 4 GB: out of our reach */
	if (size) {                             /* all ones in, the size's bits stay 0 */
		UWORD cmd = pci_read16(d, PCI_COMMAND);
		pci_write16(d, PCI_COMMAND, (UWORD)(cmd & ~(PCI_CMD_IO | PCI_CMD_MEM)));
		pci_write32(d, reg, 0xFFFFFFFFu);
		ULONG s = pci_read32(d, reg) & mask;
		pci_write32(d, reg, v);
		pci_write16(d, PCI_COMMAND, cmd);
		if (isio)
			s |= 0xFFFF0000u;
		*size = s ? ~s + 1 : 0;
	}
	return v & mask;
}

/* ---- the devices ------------------------------------------------------------ */
static const char *class_name(ULONG class)
{
	switch (class >> 8) {
	case 0x0100: return "SCSI";
	case 0x0101: return "IDE";
	case 0x0106: return "SATA";
	case 0x0108: return "NVMe";
	case 0x0200: return "network";
	case 0x0300: return "VGA";
	case 0x0401: case 0x0403: return "audio";
	case 0x0600: return "host bridge";
	case 0x0601: return "ISA bridge";
	case 0x0604: return "PCI bridge";
	case 0x0C03: return (class & 0xFF) == 0x30 ? "USB 3" : (class & 0xFF) == 0x20 ? "USB 2" : "USB 1";
	default: return "device";
	}
}

static void scan_bus(int bus, int depth)
{
	for (int dev = 0; dev < 32; dev++) {
		int fns = 1;
		for (int fn = 0; fn < fns; fn++) {
			ULONG id = raw_read(bus, dev, fn, 0);
			if ((id & 0xFFFF) == 0xFFFF || !id)
				continue;
			ULONG header = raw_read(bus, dev, fn, 0x0C) >> 16 & 0xFF;
			if (!fn && (header & 0x80))
				fns = 8;
			if (ndevs == MAXDEV)
				return;
			struct pcidev *d = &devs[ndevs++];
			*d = (struct pcidev){ (UBYTE)bus, (UBYTE)dev, (UBYTE)fn, (UBYTE)raw_read(bus, dev, fn, 0x3C),
					      (UWORD)id, (UWORD)(id >> 16), raw_read(bus, dev, fn, 8) >> 8 };
			kprintf("pci %02x:%02x.%d %04x:%04x %s\n", bus, dev, fn, d->vendor, d->device, class_name(d->class));
			if ((header & 0x7F) == 1 && depth < 8) {        /* a bridge: the bus behind it */
				int next = (int)(raw_read(bus, dev, fn, 0x18) >> 8 & 0xFF);
				if (next > bus)
					scan_bus(next, depth + 1);
			}
		}
	}
}

void pci_init(void)
{
	/* Is mechanism 1 there? Machines without PCI read back something else. */
	outb(0xCFB, 0x01);
	ULONG was = inl(0xCF8);
	outl(0xCF8, 0x80000000u);
	bool there = inl(0xCF8) == 0x80000000u;
	outl(0xCF8, was);
	if (!there)
		return;
	scan_bus(0, 0);
}

int pci_count(void) { return ndevs; }
struct pcidev *pci_dev(int i) { return i >= 0 && i < ndevs ? &devs[i] : NULL; }

struct pcidev *pci_class(ULONG class, ULONG mask, int n)
{
	for (int i = 0; i < ndevs; i++)
		if (!((devs[i].class ^ class) & mask) && !n--)
			return &devs[i];
	return NULL;
}

/* ---- the Atari PCI BIOS ------------------------------------------------------- */
enum { PCI_OK = 0, PCI_UNSUPPORTED = -2, PCI_BAD_VENDOR = -3, PCI_NOT_FOUND = -4, PCI_BAD_REG = -5,
       PCI_ERROR = -8, PCI_BAD_HANDLE = -9 };

struct pci_rsc {                        /* one resource of a device */
	UWORD next, flags;
	ULONG start, length, offset, dmaoffset;
};
struct pci_conv { ULONG adr, len; };

/* .udata: programs may read these outside supervisor mode (linker.ld) */
static struct pci_rsc rsc[MAXDEV][6] __attribute__((section(".udata")));
static struct { LONG used; ULONG callback; } card[MAXDEV];
static struct { void (*fn)(ULONG); ULONG arg; } hook[MAXDEV];

/* A handle is the device's number plus 1 in the upper word. */
static const struct pcidev *of(LONG h) { return pci_dev((int)(h >> 16) - 1); }
static LONG handle(int i) { return (LONG)(i + 1) << 16; }

static LONG find_device(ULONG id, UWORD index)      /* device in the high word, vendor in the low */
{
	bool any = false;
	if ((id & 0xFFFF) == 0xFFFF && id != 0xFFFFFFFFu)
		return PCI_BAD_VENDOR;
	for (int i = 0; i < ndevs; i++)
		if (id == 0xFFFFFFFFu || (devs[i].vendor == (UWORD)id && devs[i].device == (UWORD)(id >> 16))) {
			any = true;
			if (!index--)
				return handle(i);
		}
	(void)any;
	return PCI_NOT_FOUND;
}

static LONG find_class(ULONG class, UWORD index)    /* bits 24-26: do not compare prog-if, subclass, class */
{
	ULONG mask = (class & 1u << 24 ? 0 : 0xFFu) | (class & 1u << 25 ? 0 : 0xFF00u) | (class & 1u << 26 ? 0 : 0xFF0000u);
	for (int i = 0; i < ndevs; i++)
		if (!((devs[i].class ^ class) & mask) && !index--)
			return handle(i);
	return PCI_NOT_FOUND;
}

#define DEV(h) const struct pcidev *d = of(h); if (!d) return PCI_BAD_HANDLE
#define REG(r, align) if ((r) > 0xFF || ((r) & (align))) return PCI_BAD_REG

static LONG cfg_rb(LONG h, UWORD r, UBYTE *p) { DEV(h); REG(r, 0); *p = pci_read8(d, r); return PCI_OK; }
static LONG cfg_rw(LONG h, UWORD r, UWORD *p) { DEV(h); REG(r, 1); *p = pci_read16(d, r); return PCI_OK; }
static LONG cfg_rl(LONG h, UWORD r, ULONG *p) { DEV(h); REG(r, 3); *p = pci_read32(d, r); return PCI_OK; }
static LONG cfg_fb(LONG h, UWORD r) { DEV(h); return pci_read8(d, r & 0xFF); }
static LONG cfg_fw(LONG h, UWORD r) { DEV(h); return pci_read16(d, r & 0xFE); }
static LONG cfg_fl(LONG h, UWORD r) { DEV(h); return (LONG)pci_read32(d, r & 0xFC); }
static LONG cfg_wb(LONG h, UWORD r, UWORD v) { DEV(h); REG(r, 0); pci_write8(d, r, (UBYTE)v); return PCI_OK; }
static LONG cfg_ww(LONG h, UWORD r, UWORD v) { DEV(h); REG(r, 1); pci_write16(d, r, v); return PCI_OK; }
static LONG cfg_wl(LONG h, UWORD r, ULONG v) { DEV(h); REG(r, 3); pci_write32(d, r, v); return PCI_OK; }

/* Interrupts are shared: every hook on the line that came is called. */
static void pci_irq(int irq)
{
	for (int i = 0; i < ndevs; i++)
		if (hook[i].fn && devs[i].irq == irq)
			hook[i].fn(hook[i].arg);
}
#define L(n) static void irq##n(void) { pci_irq(n); }
L(3) L(4) L(5) L(6) L(7) L(9) L(10) L(11) L(14) L(15)
static void (*const irqs[16])(void) = { [3] = irq3, [4] = irq4, [5] = irq5, [6] = irq6, [7] = irq7,
	[9] = irq9, [10] = irq10, [11] = irq11, [14] = irq14, [15] = irq15 };

static LONG hook_int(LONG h, void (*fn)(ULONG), ULONG arg)
{
	DEV(h);
	int i = (int)(d - devs), irq = d->irq;
	if (irq > 15 || !irqs[irq] || hook[i].fn || (pc_irq_handler[irq] && pc_irq_handler[irq] != irqs[irq]))
		return PCI_ERROR;
	hook[i].arg = arg;
	hook[i].fn = fn;
	pc_irq_handler[irq] = irqs[irq];
	pc_irq_unmask(irq);
	return PCI_OK;
}
static LONG unhook_int(LONG h) { DEV(h); hook[d - devs].fn = NULL; return PCI_OK; }

static LONG special(UWORD bus, ULONG data) { (void)bus; (void)data; return PCI_UNSUPPORTED; }
static LONG unsupported(LONG h) { DEV(h); return PCI_UNSUPPORTED; }

static LONG get_resource(LONG h)
{
	DEV(h);
	struct pci_rsc *r = rsc[d - devs];
	int n = 0;
	int bars = (pci_read8(d, 0x0E) & 0x7F) == 1 ? 2 : 6;
	if (r[0].next)
		return (LONG)(uintptr_t)r;          /* asked before */
	for (int b = 0; b < bars; b++) {
		bool io;
		ULONG size, a = pci_bar(d, b, &io, &size);
		bool wide = !io && (pci_read32(d, 0x10 + 4 * b) & 6) == 4;
		if (a && size)                      /* all widths, little-endian like the CPU: order 0 */
			r[n++] = (struct pci_rsc){ sizeof *r, (UWORD)((io ? 0x4000 : 0) | 0x0700), a, size, 0, 0 };
		if (wide)
			b++;
	}
	if (!n)
		return PCI_ERROR;
	r[n - 1].flags |= 0x8000;               /* the last */
	return (LONG)(uintptr_t)r;
}

static LONG get_used(LONG h, ULONG *callback)
{
	DEV(h);
	if (card[d - devs].used == 2)
		*callback = card[d - devs].callback;
	return card[d - devs].used;
}
static LONG set_used(LONG h, ULONG callback)        /* 0 free, 1 used, else a callback */
{
	DEV(h);
	card[d - devs].used = callback > 1 ? 2 : (LONG)callback;
	card[d - devs].callback = callback;
	return PCI_OK;
}

/* Memory is where the bus has it; a program maps it first (get_resource). */
#define MEM(t, a) (*(volatile t *)mmu_map_io(a, sizeof(t)))
static LONG mem_rb(LONG h, ULONG a, UBYTE *p) { DEV(h); (void)d; *p = MEM(UBYTE, a); return PCI_OK; }
static LONG mem_rw(LONG h, ULONG a, UWORD *p) { DEV(h); (void)d; *p = MEM(UWORD, a); return PCI_OK; }
static LONG mem_rl(LONG h, ULONG a, ULONG *p) { DEV(h); (void)d; *p = MEM(ULONG, a); return PCI_OK; }
static LONG mem_fb(LONG h, ULONG a) { (void)h; return MEM(UBYTE, a); }
static LONG mem_fw(LONG h, ULONG a) { (void)h; return MEM(UWORD, a); }
static LONG mem_fl(LONG h, ULONG a) { (void)h; return (LONG)MEM(ULONG, a); }
static LONG mem_wb(LONG h, ULONG a, UWORD v) { DEV(h); (void)d; MEM(UBYTE, a) = (UBYTE)v; return PCI_OK; }
static LONG mem_ww(LONG h, ULONG a, UWORD v) { DEV(h); (void)d; MEM(UWORD, a) = v; return PCI_OK; }
static LONG mem_wl(LONG h, ULONG a, ULONG v) { DEV(h); (void)d; MEM(ULONG, a) = v; return PCI_OK; }
static LONG io_rb(LONG h, ULONG a, UBYTE *p) { DEV(h); (void)d; *p = inb((UWORD)a); return PCI_OK; }
static LONG io_rw(LONG h, ULONG a, UWORD *p) { DEV(h); (void)d; *p = inw((UWORD)a); return PCI_OK; }
static LONG io_rl(LONG h, ULONG a, ULONG *p) { DEV(h); (void)d; *p = inl((UWORD)a); return PCI_OK; }
static LONG io_fb(LONG h, ULONG a) { (void)h; return inb((UWORD)a); }
static LONG io_fw(LONG h, ULONG a) { (void)h; return inw((UWORD)a); }
static LONG io_fl(LONG h, ULONG a) { (void)h; return (LONG)inl((UWORD)a); }
static LONG io_wb(LONG h, ULONG a, UWORD v) { DEV(h); (void)d; outb((UWORD)a, (UBYTE)v); return PCI_OK; }
static LONG io_ww(LONG h, ULONG a, UWORD v) { DEV(h); (void)d; outw((UWORD)a, v); return PCI_OK; }
static LONG io_wl(LONG h, ULONG a, ULONG v) { DEV(h); (void)d; outl((UWORD)a, v); return PCI_OK; }

static LONG machine_id(void) { return 0; }
static LONG pagesize(void) { return 4096; }
/* RAM and the buses have the same addresses here. */
static LONG same(ULONG a, struct pci_conv *c) { c->adr = a; c->len = 0xFFFFFFFFu - a; return PCI_OK; }
static LONG same_dev(LONG h, ULONG a, struct pci_conv *c) { DEV(h); (void)d; return same(a, c); }

static struct {
	ULONG subcookie, version;
	const void *fn[44];
} pcibios __attribute__((section(".udata"))) = {
	COOKIE('_', 'P', 'C', 'I'), 0x00010000, {
	find_device, find_class, cfg_rb, cfg_rw, cfg_rl, cfg_fb, cfg_fw, cfg_fl, cfg_wb, cfg_ww, cfg_wl,
	hook_int, unhook_int, special, unsupported /* Get_routing */, unsupported /* Set_interrupt */,
	get_resource, get_used, set_used,
	mem_rb, mem_rw, mem_rl, mem_fb, mem_fw, mem_fl, mem_wb, mem_ww, mem_wl,
	io_rb, io_rw, io_rl, io_fb, io_fw, io_fl, io_wb, io_ww, io_wl,
	machine_id, pagesize, same_dev, same_dev, same, same } };

void pci_cookie(void);
void pci_cookie(void)
{
	if (ndevs)
		cookie_add(COOKIE('_', 'P', 'C', 'I'), (LONG)(uintptr_t)&pcibios);
}
