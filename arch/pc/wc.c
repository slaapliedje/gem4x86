/* Write combining for the screen: the processor collects neighbouring writes
 * and sends them to the graphics card as one burst. Three ways to ask for it:
 *
 *   PAT    (Pentium III on, Athlon on) a page attribute; it works over an
 *          uncached MTRR that the BIOS set for the PCI addresses
 *   MTRR   (Pentium Pro, Pentium II) a free variable range register
 *   UWCCR  (AMD K6-2 from stepping 8, K6-III) its two ranges of their own
 *
 * Boot word "nowc" leaves it off. */
#include <tos/types.h>
#include <tos/arch.h>
#include <tos/bios.h>
#include <tos/fb.h>
#include <tos/kprintf.h>
#include <tos/panic.h>

void pc_cpuid(ULONG leaf, ULONG sub, ULONG *r);
bool mmu_combine(ULONG a, ULONG len);   /* mmu.c: PAT entry 1 for these pages */

#define MSR_MTRRCAP  0xFE
#define MSR_PAT      0x277
#define MSR_K6_UWCCR 0xC0000085u

static void rdmsr(ULONG n, ULONG *lo, ULONG *hi)
{
	__asm__ volatile("rdmsr" : "=a"(*lo), "=d"(*hi) : "c"(n));
}

static void wrmsr(ULONG n, ULONG lo, ULONG hi)
{
	__asm__ volatile("wrmsr" : : "c"(n), "a"(lo), "d"(hi));
}

static void wbinvd(void) { __asm__ volatile("wbinvd" : : : "memory"); }

/* the smallest power-of-two block, at least `least', that holds [a, a+len) */
static ULONG block(ULONG a, ULONG len, ULONG least, ULONG *base)
{
	ULONG size = least;
	while (size && ((a & ~(size - 1)) + size) - a < len)
		size <<= 1;
	*base = size ? a & ~(size - 1) : 0;
	return size;
}

static bool by_mtrr(ULONG a, ULONG len)
{
	ULONG lo, hi, base, size = block(a, len, 0x1000, &base);
	rdmsr(MSR_MTRRCAP, &lo, &hi);
	if (!size || !(lo & 0x400))
		return false;
	for (ULONG i = 0; i < (lo & 0xFF); i++) {
		ULONG m, mh;
		rdmsr(0x201 + 2 * i, &m, &mh);
		if (m & 0x800)
			continue;               /* in use */
		wbinvd();
		wrmsr(0x200 + 2 * i, base | 1, 0);
		wrmsr(0x201 + 2 * i, (~(size - 1) & 0xFFFFF000u) | 0x800, 0xF);
		wbinvd();
		return true;
	}
	return false;
}

/* each half: the base's bits 31-17, a mask of the same bits, WC (2), UC (1) */
static bool by_uwccr(ULONG a, ULONG len)
{
	ULONG lo, hi, base, size = block(a, len, 0x20000, &base);
	if (!size)
		return false;
	rdmsr(MSR_K6_UWCCR, &lo, &hi);
	wbinvd();
	wrmsr(MSR_K6_UWCCR, (base & 0xFFFE0000u) | (~(size - 1) >> 15 & 0x1FFFC) | 2, hi);
	return true;
}

/* The AMD K6's own switches: what the BIOS made of them, for the log, and write allocation (a write that misses the cache
 * brings its line in) for all of the RAM, if the BIOS left it off. Boot word "nok6": hands off. */
void k6_switches(ULONG ram);
void k6_switches(ULONG ram)
{
	ULONG id[4], one[4], ef, wh, uw, ps, h;
	pc_cpuid(0, 0, id);
	if (!id[0] || id[1] != 0x68747541)      /* "Auth"enticAMD */
		return;
	pc_cpuid(1, 0, one);
	ULONG model = one[0] >> 4 & 15, step = one[0] & 15;
	if ((one[0] >> 8 & 15) != 5 || model < 8 || (model == 8 && step < 8))
		return;
	rdmsr(0xC0000080u, &ef, &h);
	rdmsr(0xC0000082u, &wh, &h);
	rdmsr(MSR_K6_UWCCR, &uw, &h);
	ps = 0;
	if (model == 13 || model == 9)
		rdmsr(0xC0000087u, &ps, &h);
	ULONG t0 = sv.hz_200;                   /* and how fast it runs */
	while (sv.hz_200 == t0)
		;
	ULONG a, b, d;
	__asm__ volatile("rdtsc" : "=a"(a), "=d"(d));
	for (t0 = sv.hz_200; sv.hz_200 - t0 < 20;)
		;
	__asm__ volatile("rdtsc" : "=a"(b), "=d"(d));
	kprintf("k6: %lu MHz, EFER %08lx, WHCR %08lx, UWCCR %08lx, PSOR %08lx\n", (b - a) / 100000, ef, wh, uw, ps);
	if (cmdline_has("nok6"))
		return;
	ULONG s;
	/* (EFER's bit 3, writes that don't wait in line, was tried on a K6-III+ with Unreal Tournament: 19.2 pictures a second
	 * before, 19.4 after. It isn't worth the weaker order.) */
	if (wh & 0xFFFF0000u)
		return;
	s = arch_irq_save();
	wbinvd();
	wrmsr(0xC0000082u, (ram >> 22) << 22 | 1u << 16, 0);
	arch_irq_restore(s);
	kprintf("k6: write allocation for %lu MB\n", ram >> 20);
}

void fb_combine(void);
void fb_combine(void)
{
	ULONG id[4], one[4], a = (ULONG)(uintptr_t)fb.base, len = fb_mem ? fb_mem : (ULONG)fb.pitch * (ULONG)fb.height;
	const char *how = NULL;
	if (!fb.base || cmdline_has("nowc"))
		return;
	pc_cpuid(0, 0, id);
	if (!id[0])
		return;                         /* a 386 or a 486 */
	pc_cpuid(1, 0, one);
	ULONG family = one[0] >> 8 & 15, model = one[0] >> 4 & 15, step = one[0] & 15;
	ULONG s = arch_irq_save();
	if (one[3] & 1u << 16) {
		ULONG lo, hi;
		rdmsr(MSR_PAT, &lo, &hi);
		wbinvd();
		wrmsr(MSR_PAT, (lo & ~0xFF00u) | 0x0100, hi);   /* entry 1: write combining */
		wbinvd();
		if (mmu_combine(a, len))
			how = "PAT";
	}
	if (!how && one[3] & 1u << 12 && by_mtrr(a, len))
		how = "MTRR";
	if (!how && id[1] == 0x68747541u && family == 5 &&      /* "Auth"enticAMD */
	    (model == 9 || model == 13 || (model == 8 && step >= 8)) && by_uwccr(a, len))
		how = "UWCCR";
	arch_irq_restore(s);
	if (how)
		kprintf("fb: write combining by %s\n", how);
}
