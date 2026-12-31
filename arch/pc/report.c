/* What this machine has, as a text file: C:\HWINFO.TXT, written at every
 * start with the boot word "report", before anything that may fail later.
 * For a PC that nobody can look at from outside. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/fb.h>
#include <tos/gemdos.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/panic.h>
#include "io.h"
#include "pci.h"

LONG fb_mode(LONG n, LONG *w, LONG *h);         /* fb.c */

bool pc_memory(int n, uint64_t *base, uint64_t *len, ULONG *type);
void pc_cpuid(ULONG leaf, ULONG sub, ULONG *r);
extern UBYTE log_ring[];
extern volatile ULONG log_count;
void remote_work(void);
void clock_work(void);

static char buf[512];
static int at;
static LONG file;
static bool bad;

static void flush(void)
{
	if (at && Fwrite(file, at, buf) != at)
		bad = true;
	at = 0;
}
static void ch(int c)
{
	buf[at++] = (char)c;
	if (at == (int)sizeof buf)
		flush();
}
static void str(const char *s) { for (; *s; s++) { if (*s == '\n') ch('\r'); ch(*s); } }
static void hex(ULONG v, int digits) { while (digits--) ch("0123456789abcdef"[v >> (4 * digits) & 15]); }
static void hex64(uint64_t v) { hex((ULONG)(v >> 32), 8); hex((ULONG)v, 8); }
static void dec(ULONG v) { if (v >= 10) dec(v / 10); ch((int)('0' + v % 10)); }

/* The BIOS's own description of the PC (SMBIOS): maker, model, board, slots, memory. */
static void smbios(void)
{
	const UBYTE *p = NULL, *e;
	for (ULONG a = 0xF0000; a < 0xFFFE0 && !p; a += 16)
		if (!memcmp((const void *)(uintptr_t)a, "_SM_", 4))
			p = (const UBYTE *)(uintptr_t)a;
	if (!p) {
		str("none\n");
		return;
	}
	ULONG table, len = (ULONG)(p[0x16] | p[0x17] << 8);
	memcpy(&table, p + 0x18, 4);
	if (!mmu_map_io(table, len))
		return;
	p = (const UBYTE *)(uintptr_t)table;
	e = p + len;
	while (p + 4 < e && p[0] != 127 && p[1] >= 4) {
		const UBYTE *s = p + p[1];
		bool show = p[0] <= 4 || p[0] == 9 || p[0] == 10 || p[0] == 16 || p[0] == 17;
		if (show) {
			str("type ");
			dec(p[0]);
			ch(':');
			for (int i = 4; i < p[1]; i++) {
				/* the serial numbers and the UUID are nobody's business */
				bool own = p[0] == 1 && ((i >= 8 && i < 24) || i == 7);
				ch(' ');
				hex(own ? 0 : p[i], 2);
			}
			str("\n");
		}
		for (int n = 1; s < e && *s; n++) {
			/* which field names this string? skip the ones that are serial numbers or asset tags */
			bool own = (p[0] == 1 && p[1] > 7 && p[7] == n) || (p[0] == 2 && ((p[1] > 7 && p[7] == n) || (p[1] > 8 && p[8] == n))) ||
				   (p[0] == 3 && ((p[1] > 7 && p[7] == n) || (p[1] > 8 && p[8] == n))) ||
				   (p[0] == 4 && ((p[1] > 0x20 && p[0x20] == n) || (p[1] > 0x21 && p[0x21] == n))) ||
				   (p[0] == 17 && ((p[1] > 0x18 && p[0x18] == n) || (p[1] > 0x19 && p[0x19] == n)));
			if (show)
				str("    \"");
			for (; s < e && *s; s++)
				if (show && !own)
					ch(*s >= 32 && *s < 127 ? *s : '?');
			if (show)
				str(own ? "(left out)\"\n" : "\"\n");
			s++;
		}
		if (s == p + p[1])                      /* no strings: two zeros all the same */
			s++;
		p = s + 1;
	}
}

#ifndef __x86_64__
static void num(ULONG v)
{
	char b[12];
	int n = 0;
	do
		b[n++] = (char)('0' + v % 10);
	while (v /= 10);
	while (n)
		ch(b[--n]);
}
#endif

/* The network chips, first of all and a line each: what a driver would be for. apps/chips reads these. */
static void network(void)
{
	static const struct { UWORD vendor, from, to; const char *name; } known[] = {
		{ 0x10DE, 0x0AB0, 0x0AB3, "Nvidia nForce, MCP79" }, { 0x10DE, 0x0760, 0x0763, "Nvidia nForce, MCP77" },
		{ 0x14E4, 0x4328, 0x4328, "Broadcom BCM4321" }, { 0x14E4, 0x432B, 0x432B, "Broadcom BCM4322" },
		{ 0x14E4, 0x4353, 0x4353, "Broadcom BCM43224" }, { 0x14E4, 0x4331, 0x4331, "Broadcom BCM4331" },
		{ 0x14E4, 0, 0xFFFF, "Broadcom" }, { 0x10DE, 0, 0xFFFF, "Nvidia" }, { 0x8086, 0, 0xFFFF, "Intel" },
		{ 0x10EC, 0, 0xFFFF, "Realtek" }, { 0x168C, 0, 0xFFFF, "Atheros" }, { 0x11AB, 0, 0xFFFF, "Marvell" },
		{ 0x10B7, 0, 0xFFFF, "3Com" } };
	int found = 0;
	str("\n== network ==\n");
	for (int i = 0; i < pci_count(); i++) {
		const struct pcidev *d = pci_dev(i);
		if (d->class >> 16 != 2)
			continue;
		found++;
		hex(d->vendor, 4); ch(':'); hex(d->device, 4);
		str(" rev "); hex(pci_read8(d, 8), 2);
		str(" sub "); hex(pci_read16(d, 0x2C), 4); ch(':'); hex(pci_read16(d, 0x2E), 4);
		str(d->class >> 8 == 0x0200 ? " wired, " : " Wi-Fi or other, ");
		unsigned k = 0;
		while (k < sizeof known / sizeof *known &&
		       (known[k].vendor != d->vendor || d->device < known[k].from || d->device > known[k].to))
			k++;
		str(k < sizeof known / sizeof *known ? known[k].name : "unknown maker");
		str("\n");
	}
	if (!found)
		str("none on the PCI buses\n");
}

static void isa(void)                           /* what answers at the usual places of the ISA bus */
{
	static const struct { UWORD port; const char *what; } t[] = {
		{ 0x3F8, "COM1" }, { 0x2F8, "COM2" }, { 0x3E8, "COM3" }, { 0x2E8, "COM4" }, { 0x378, "LPT1" }, { 0x278, "LPT2" }, { 0x3BC, "LPT mono" },
		{ 0x388, "AdLib" }, { 0x330, "MPU-401" }, { 0x201, "joystick" }, { 0x220, "Sound Blaster 220" }, { 0x240, "Sound Blaster 240" },
		{ 0x240, "Ultrasound 240" }, { 0x530, "Windows Sound System" }, { 0x300, "network 300" }, { 0x280, "network 280" },
		{ 0x320, "network 320" }, { 0x340, "network 340" }, { 0x360, "network 360" }, { 0x3F0, "floppy" }, { 0x1F0, "IDE 1" }, { 0x170, "IDE 2" } };
	for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
		hex(t[i].port, 3);
		ch(':');
		for (UWORD k = 0; k < 8; k++) {
			ch(' ');
			/* not the data ports of the disks and the floppy, nor the serial ports' received byte */
			if (((t[i].port & 0xF8F) == 0x180 || t[i].port == 0x1F0 || t[i].port == 0x170 || (t[i].port & 0xF) == 8) && !k)
				str("--");
			else
				hex(inb((UWORD)(t[i].port + k)), 2);
		}
		str("  ");
		str(t[i].what);
		str("\n");
	}
}

void arch_report(void)
{
	ULONG r[4], n;
	uint64_t b, l;
	if (!cmdline_has("report"))
		return;
	file = Fcreate("C:\\HWINFO.TXT", 0);
	if (file < 0) {
		kprintf("report: C:\\HWINFO.TXT: error %ld\n", file);
		return;
	}
	at = 0;
	str("gem4x86 " TOSX_VERSION " (" __DATE__ " " __TIME__ ")\n");
	network();
#ifndef __x86_64__
	LONG mw, mh;
	str("\n== screen sizes in 16-bit colour ==\n");
	for (LONG i = 0; fb_mode(i, &mw, &mh); i++) {
		num((ULONG)mw);
		ch('x');
		num((ULONG)mh);
		str("\n");
	}
#endif
	str("\n== start-up messages ==\n");
	for (n = log_count > 32768 ? log_count - 32768 : 0; n < log_count; n++) {
		int c = log_ring[n % 32768];
		if (c == '\n')
			str("\n");
		else if (c >= 32 && c < 127)
			ch(c);
	}
	str("\n== processor ==\n");
	pc_cpuid(0, 0, r);
	if (!r[1])
		str("no CPUID: a 386 or an early 486\n");
	else {
		ULONG max = r[0] > 0x20 ? 0x20 : r[0];
		for (ULONG k = 0; k < 2; k++)
			for (ULONG i = 0; i <= max; i++) {
				pc_cpuid((k << 31) + i, 0, r);
				if (k && !i)
					max = r[0] > 0x80000008u ? 8 : r[0] >= 0x80000000u ? r[0] - 0x80000000u : 0;
				hex((k << 31) + i, 8);
				for (int q = 0; q < 4; q++) {
					ch(' ');
					/* leaf 3 is the Pentium III's serial number */
					hex(!k && i == 3 ? 0 : r[q], 8);
				}
				str("  ");
				for (int q = 0; q < 16; q++) {
					int c = ((const UBYTE *)r)[q];
					ch(c >= 32 && c < 127 && !(!k && i == 3) ? c : '.');
				}
				str("\n");
			}
	}
	str("\n== memory map ==\n");
	for (int i = 0; pc_memory(i, &b, &l, &n); i++) {
		hex64(b);
		str(" + ");
		hex64(l);
		str(n == 1 ? "  RAM\n" : n == 3 ? "  ACPI\n" : "  reserved\n");
	}
	str("\n== PCI ==\n");
	for (int i = 0; i < pci_count(); i++) {
		const struct pcidev *d = pci_dev(i);
		hex(d->bus, 2); ch(':'); hex(d->dev, 2); ch('.'); hex(d->fn, 1); ch(' ');
		hex(d->vendor, 4); ch(':'); hex(d->device, 4); str(" class "); hex(d->class, 6);
		for (int k = 0; k < 256; k += 4) {
			if (k % 32 == 0) {
				str("\n  ");
				hex((ULONG)k, 2);
				ch(':');
			}
			ch(' ');
			hex(pci_read32(d, k), 8);
		}
		str("\n");
	}
	str("\n== ISA ports ==\n");
	isa();
	str("\n== what the BIOS says ==\n");
	smbios();
	str("\nend of report\n");
	flush();
	LONG c = Fclose(file);
	kprintf("report: C:\\HWINFO.TXT %s\n", bad || c < 0 ? "is not complete: the disk is full?" : "written");
}

void usb_work(void);
void arch_work(void) { remote_work(); clock_work(); usb_work(); }
