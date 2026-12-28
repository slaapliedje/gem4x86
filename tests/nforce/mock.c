/* A stand-in for the MCP79's Ethernet, for arch/pc/net/nforce.c: no emulator has one. It
 * knows only what the driver was written from, so it finds slips, not misunderstandings.
 * Built with gcc -m32 (addresses are 32 bits). */
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
#define mock 1
#include "../../arch/pc/net/nforce.c"

struct sv_mock svm;
static ULONG reg[0x400], phyr[32];
static ULONG rxat, txat, nsent, dead;
static bool stuck;
static UBYTE last[2048];
static int lastlen, bad;
static UBYTE *low;

static void check(bool ok, const char *what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); bad += !ok; }

ULONG nr(volatile UBYTE *b, ULONG o)
{
	(void)b;
	if (dead)
		return dead == 1 ? 0xFFFFFFFFu : o == 0xA8 ? 0x04030200u : 0x8001;
	return reg[o / 4];
}

void nw(volatile UBYTE *b, ULONG o, ULONG v)
{
	(void)b;
	if (o == 0x190) {                               /* the PHY, at address 1; 8000: stop */
		int at = v >> 5 & 31, k = v & 31;
		if (v & 0x8000)
			return;
		reg[0x180 / 4] = at == 1 ? 0 : 1;
		if (at == 1 && (v & 0x400))
			phyr[k] = k ? reg[0x194 / 4] : reg[0x194 / 4] & 0x7DFF;
		else if (at == 1)
			reg[0x194 / 4] = phyr[k];
		return;
	}
	if (o == 0x034 && v)                            /* the reset forgets these */
		reg[0xA8 / 4] = reg[0xAC / 4] = reg[0x10C / 4] = 0;
	if (o == 0x144 && (v & 0x10))
		rxat = txat = 0;
	reg[o / 4] = v;
	if (o == 0x144 && (v & 2))
		reg[0x130 / 4] |= 1u << 31;
	if (o == 0x144 && (v & 1) && (reg[0x84 / 4] & 1) && !stuck) {
		struct desc *t = (void *)(uintptr_t)reg[0x100 / 4];
		while (t[txat].flags >> 31) {
			lastlen = (int)(t[txat].flags & 0x3FFF) + 1;
			memcpy(last, (void *)(uintptr_t)t[txat].lo, (size_t)lastlen);
			t[txat].flags &= ~(1u << 31);
			txat = (txat + 1) % ((reg[0x108 / 4] & 0xFFFF) + 1);
			nsent++;
		}
	}
}

static bool arrive(int len, int tag, ULONG extra)
{
	struct desc *d = (struct desc *)(uintptr_t)reg[0x104 / 4] + rxat;
	if (!(reg[0x94 / 4] & 1) || !(d->flags >> 31))
		return false;
	memset((void *)(uintptr_t)d->lo, tag, (size_t)len);
	d->lo = 0xDEADBEEF;                             /* as the chip does */
	d->flags = 1u << 29 | extra | (ULONG)len;
	rxat = (rxat + 1) % ((reg[0x108 / 4] >> 16) + 1);
	return true;
}

void net_us(int us) { (void)us; }
volatile void *mmu_map_io(ULONG a, ULONG n) { (void)a; (void)n; return reg; }
void *dma_alloc(ULONG n) { void *q = low; low += (n + 4095) & ~4095u; return q; }
ULONG pci_bar(const struct pcidev *d, int n, bool *io, ULONG *size) { (void)d; (void)size; *io = false; return n ? 0 : 0xD0000000u; }
UWORD pci_read16(const struct pcidev *d, int o) { (void)d; (void)o; return 0; }
UBYTE pci_read8(const struct pcidev *d, int o) { (void)d; (void)o; return 0; }
void pci_write16(const struct pcidev *d, int o, UWORD v) { (void)d; (void)o; (void)v; }
void pci_enable(const struct pcidev *d, UWORD c) { (void)d; (void)c; }

int main(void)
{
	struct pcidev d = { .vendor = 0x10DE, .device = 0x0AB0 }, other = { .vendor = 0x8086, .device = 0x100E };
	UBYTE f[2048];
	low = mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	check(!nforce_probe(&other), "another maker's card is left alone");
	dead = 1;
	check(!nforce_probe(&d), "a chip that isn't there");
	dead = 2;
	check(!nforce_probe(&d), "a chip that is always busy");
	dead = 0;
	reg[0xA8 / 4] = 0x33221100; reg[0xAC / 4] = 0x5544;
	phyr[2] = 0x1C; phyr[3] = 0xC912; phyr[0x17] = 1; phyr[1] = 0x7949;
	struct netcard *c = nforce_probe(&d);
	check(c != NULL, "the chip is started");
	if (!c)
		return 1;
	check(!memcmp(c->mac, "\x00\x11\x22\x33\x44\x55", 6), "its address");
	check(reg[0xA8 / 4] == 0x33221100 && reg[0xAC / 4] == 0x5544, "the address is there after the reset");
	check(phyr[9] & 0x200, "gigabit is offered");
	check(!c->link(), "no link yet");
	phyr[1] |= 0x24; phyr[5] = 0x1E1; phyr[10] = 0x800;
	sv.hz_200 += 60;
	check(c->recv(f, 1536) == 0 && c->link() && (reg[0x110 / 4] & 0xFFF) == 50 && !(reg[0x80 / 4] & 2), "link at 1000, full duplex");
	bool ok = true;
	for (int i = 0; i < 100 && ok; i++) {
		memset(f, i, 700);
		ok = c->send(f, i % 2 ? 700 : 42) && lastlen == (i % 2 ? 700 : 60) && last[41] == i && (i % 2 || !last[42]);
	}
	check(ok && nsent == 100, "100 frames out, short ones filled up");
	ok = true;
	for (int i = 0; i < 200 && ok; i++)
		ok = arrive(60 + i * 7, i, 0) && c->recv(f, 1536) == 60 + i * 7 && f[0] == (UBYTE)i && f[59 + i * 7] == (UBYTE)i && !c->recv(f, 1536);
	check(ok, "200 frames in, one by one");
	int in = 0, out = 0;
	while (arrive(100, in, 0))
		in++;
	while (c->recv(f, 1536) == 100 && f[5] == out)
		out++;
	check(in == 31 && out == 31, "31 at once, in order");
	check(arrive(100, 7, 1u << 30) && c->recv(f, 1536) == -1 && arrive(100, 8, 0) && c->recv(f, 1536) == 100 && f[0] == 8, "a damaged one is left out");
	phyr[10] = 0;
	sv.hz_200 += 250;
	c->recv(f, 1536);
	check((reg[0x110 / 4] & 0xFFF) == 100 && (reg[0xC0 / 4] & 3) == 1 && (reg[0x94 / 4] & 1) && (reg[0x84 / 4] & 1), "another cable: link at 100");
	check(arrive(64, 9, 0) && c->recv(f, 1536) == 64, "and frames still come");
	/* the transmitter hangs on what it gets without a link, as the real one did */
	ULONG was = nsent; phyr[1] &= ~0x24; phyr[9] = 0x200; sv.hz_200 += 250; c->recv(f, 1536);
	check(c->send(f, 100) && nsent == was, "nothing is sent without a link");
	phyr[1] |= 0x24; sv.hz_200 += 60; c->recv(f, 1536);
	check(c->link() && c->send(f, 100) && nsent == was + 1 && arrive(70, 3, 0) && c->recv(f, 1536) == 70, "after it both ways work");
	stuck = true; sv.hz_200 += 1; c->send(f, 100); stuck = false;
	sv.hz_200 += 450; c->recv(f, 1536);
	check(c->send(f, 200) && lastlen == 200, "a hanging transmitter is started again");
	phyr[1] &= ~0x24; phyr[9] = 0x200;
	for (int i = 0; i < 20; i++) { sv.hz_200 += 60; c->recv(f, 1536); }
	check(!c->link() && !(phyr[9] & 0x200) && (phyr[0] & 0x1000), "no link at gigabit: 100 is tried");
	phyr[1] |= 0x24;
	sv.hz_200 += 60; c->recv(f, 1536);
	check(c->link() && (reg[0x110 / 4] & 0xFFF) == 100, "and works");
	phyr[1] &= ~0x24;
	for (int i = 0; i < 20; i++) { sv.hz_200 += 250; c->recv(f, 1536); if (phyr[9] & 0x200) break; }
	check(phyr[9] & 0x200, "gone again: gigabit has its turn");
	return bad != 0;
}
