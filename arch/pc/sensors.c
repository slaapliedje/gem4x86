/* How the computer is doing: the processor's load, and on Macs what the SMC knows, the chip that looks after
 * temperatures, fans and battery (ports 300h and 304h; how to ask it is from Linux's applesmc). Only read, never written. */
#include <tos/types.h>
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/sensors.h>
#include "io.h"
#include "pci.h"

/* ---- load ------------------------------------------------------------------------- */
void pc_cpuid(ULONG leaf, ULONG sub, ULONG *r);
static uint64_t idle_cycles, seen_idle, seen_at;
static ULONG tick_cycles, seen_tick, idle_ticks, seen_idle_ticks;
static volatile bool idling;
static volatile uint64_t woke;          /* when the interrupt came that ended the wait */
static bool tsc, smc;

static uint64_t now(void)
{
	ULONG lo, hi;
	__asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
	return (uint64_t)hi << 32 | lo;
}

void idle_halt(void);
void idle_halt(void)                    /* arch_idle: until the next interrupt */
{
	uint64_t t = tsc ? now() : 0;
	woke = 0;
	idling = true;
	__asm__ volatile("sti; hlt");
	idling = false;
	if (tsc)                                /* up to the interrupt: what that does is work */
		idle_cycles += (woke ? woke : now()) - t;
}

void idle_irq(void);
void idle_irq(void)                     /* cpu.c: an interrupt begins */
{
	if (idling && tsc && !woke)
		woke = now();
}

void idle_tick(void);
void idle_tick(void) { idle_ticks += idling; }          /* the timer: without a cycle counter that has to do */

/* What was not spent waiting, against what the cycle counter can do (some stop it while they wait: then
 * it has counted nothing but the work). */
static LONG load(void)
{
	ULONG t = sv.hz_200, dt = t - seen_tick;
	LONG r = 0;
	if (!dt)
		return -1;
	if (tsc && tick_cycles) {
		uint64_t c = now(), i = idle_cycles, all = c - seen_at, idle = i - seen_idle;
		ULONG busy = (ULONG)((all > idle ? all - idle : 0) >> 10), most = (tick_cycles >> 10) * dt;
		r = most / 1000 ? (LONG)(busy / (most / 1000)) : 0;
		seen_at = c;
		seen_idle = i;
	} else {
		ULONG i = idle_ticks - seen_idle_ticks;
		r = (LONG)(1000 - (i > dt ? dt : i) * 1000 / dt);
		seen_idle_ticks = idle_ticks;
	}
	seen_tick = t;
	return r < 0 ? 0 : r > 1000 ? 1000 : r;
}

/* ---- the SMC ------------------------------------------------------------------------ */
static bool until(UBYTE val, UBYTE mask)                /* at most about 20 ms */
{
	for (int i = 0; i < 20000; i++) {
		if ((inb(0x304) & mask) == val)
			return true;
		(void)inb(0x61);
	}
	return false;
}

static bool give(UBYTE v)
{
	if (!until(0, 2) || !until(4, 4))
		return false;
	outb(0x300, v);
	return true;
}

static bool get(const char *key, UBYTE *d, int n)
{
	if (!until(0, 4) || !until(0, 2))
		return false;
	outb(0x304, 0x10);
	for (int i = 0; i < 4; i++)
		if (!give((UBYTE)key[i]))
			return false;
	if (!give((UBYTE)n))
		return false;
	for (int i = 0; i < n; i++) {
		if (!until(5, 5))
			return false;
		d[i] = inb(0x300);
	}
	for (int i = 0; i < 16 && (inb(0x304) & 1); i++)
		(void)inb(0x300);
	return true;
}

static LONG word(const char *key)       /* 16 bits, high byte first; -1: no such thing */
{
	UBYTE d[2];
	return get(key, d, 2) ? d[0] << 8 | d[1] : -1;
}

static LONG temperature(const char *key)
{
	LONG v = word(key);
	return v <= 0 || v >= 0x7F00 ? -1 : v * 10 / 256;
}

static LONG fan(const char *key) { LONG v = word(key); return v < 0 ? -1 : v / 4; }

void sensors_init(void);
void sensors_init(void)
{
	ULONG r[4] = { 0 };
	UBYTE d[4];
	pc_cpuid(1, 0, r);
	if (r[3] >> 4 & 1) {
		ULONG t = sv.hz_200;
		while (sv.hz_200 == t)
			;
		uint64_t a = now();
		while (sv.hz_200 - t < 9)
			;
		tick_cycles = (ULONG)((now() - a) >> 3);
		tsc = true;
	}
	/* 300h is where network cards are on other PCs: only if something here is Apple's */
	for (int i = 0; i < pci_count() && !smc; i++)
		if (pci_read16(pci_dev(i), 0x2C) == 0x106B)
			smc = get("#KEY", d, 4) && (d[2] || d[3]);
	if (smc) {
		void gmux_init(void);           /* gmux.c: only on a Mac */
		gmux_init();
	}
	if (smc)
		kprintf("smc: %d values: temperatures, fans, battery\n", d[2] << 8 | d[3]);
}

LONG sensors_get(struct sensors *s);
LONG sensors_get(struct sensors *s)
{
	static ULONG when;
	static struct sensors k = { sizeof k, 0, -1, -1, { -1, -1 }, -1, -1, -1, -1, -1 };
	ULONG at = (ULONG)(uintptr_t)s;
	if ((at & 3) || at < sv.membot || at > sv.phystop - sizeof *s || s->size != (LONG)sizeof *s)
		return 0;
	if (smc && (!when || sv.hz_200 - when > 700)) {         /* every four seconds is enough */
		UBYTE d[1];
		LONG full = word("B0FC");
		when = sv.hz_200 | 1;
		k.cpu = temperature("TC0D");
		if (k.cpu < 0)
			k.cpu = temperature("TC0P");
		k.graphics = temperature("TG0D");
		k.fan[0] = fan("F0Ac");
		k.fan[1] = fan("F1Ac");
		k.left = word("B0RM");
		k.battery = full > 0 && k.left >= 0 ? (k.left * 100 + full / 2) / full : -1;
		if (k.battery > 100)
			k.battery = 100;
		k.current = (short)word("B0AC");
		k.voltage = word("B0AV");
		k.mains = get("BATP", d, 1) ? !d[0] : -1;
	}
	LONG l = load();
	if (l >= 0)
		k.load = l;
	*s = k;
	return 1;
}
