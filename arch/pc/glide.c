/* X_GLIDE (tos/glide.h): a 3dfx card in the hands of a program. */
#ifndef __x86_64__                      /* (the mode has to come back by the card's BIOS) */
#include <tos/types.h>
#include <tos/bios.h>
#include <tos/fb.h>
#include <tos/arch.h>
#include <tos/glide.h>
#include "io.h"
#include "pci.h"

bool mmu_map_screen(ULONG a, ULONG len);
int x86_curpid(void);
void fb_again(void);
bool scr_lent_to(int pid);              /* vmio.c */

static const struct pcidev *card;
static ULONG ports;
static int owner = -1;
static ULONG times;                     /* how often it was taken */

static ULONG there(void)                 /* a card we could give: device << 16 | vendor, or 0 */
{
	for (int i = 0; i < pci_count(); i++) {
		const struct pcidev *d = pci_dev(i);
		if (d->vendor == 0x121A && (d->device == 3 || d->device == 5 || d->device == 9))
			return (ULONG)d->device << 16 | d->vendor;
	}
	return 0;
}

static bool take(struct glide_card *g)
{
	bool isio;
	for (int i = 0; !card && i < pci_count(); i++) {
		const struct pcidev *d = pci_dev(i);
		if (d->vendor != 0x121A || (d->device != 3 && d->device != 5 && d->device != 9))
			continue;
		ULONG rl, ml, r = pci_bar(d, 0, &isio, &rl), m = pci_bar(d, 1, &isio, &ml), p = pci_bar(d, 2, &isio, NULL);
		if (!r || !m || !p || !isio || !mmu_map_screen(r, rl) || !mmu_map_screen(m, ml))
			continue;
		card = d;
		ports = p;
	}
	if (!card || (owner >= 0 && owner != x86_curpid()))
		return false;
	if (owner < 0)
		times = (times + 1) & 0xFFFFFF;
	owner = x86_curpid();
	g->id = (ULONG)card->device << 16 | card->vendor;
	g->where = (ULONG)card->bus << 8 | (ULONG)card->dev << 3 | card->fn;
	g->regs = pci_bar(card, 0, &isio, &g->regs_len);
	g->mem = pci_bar(card, 1, &isio, &g->mem_len);
	g->io = ports;
	return true;
}

static bool ours(ULONG p, bool write, ULONG v)
{
	static bool there;                      /* CF8 points to the card */
	if (p >= ports && p < ports + 0x100)
		return true;
	if (p >= 0x3B0 && p <= 0x3DF)
		return true;
	if (p == 0xCF8) {
		if (write)
			there = (v >> 8 & 0xFFFF) == ((ULONG)card->bus << 8 | (ULONG)card->dev << 3 | card->fn);
		return true;
	}
	return p >= 0xCFC && p <= 0xCFF && there;
}

LONG glide_xbios(LONG op, ULONG a, ULONG b);
LONG glide_xbios(LONG op, ULONG a, ULONG b)
{
	if (op == 0) {
		struct glide_card *g = (struct glide_card *)(uintptr_t)a;
		return !(a & 3) && a >= sv.membot && a <= sv.phystop - sizeof *g && g->size == (LONG)sizeof *g &&
		       scr_lent_to(x86_curpid()) && take(g);
	}
	if (op == 4)
		return (LONG)there();
	if (op == 3)
		return (LONG)(times << 1) | (owner >= 0);
	if (owner < 0 || owner != x86_curpid())
		return 0;
	if (op == 2) {
		owner = -1;
		fb_again();
		return 1;
	}
	UWORD p = (UWORD)a;
	if (op != 1 || !ours(p, a >> 24, b))
		return -1;
	switch (a >> 16) {
	case 1: return inb(p);
	case 2: return inw(p);
	case 4: return (LONG)inl(p);
	case 0x101: outb(p, (UBYTE)b); break;
	case 0x102: outw(p, (UWORD)b); break;
	case 0x104: outl(p, b); break;
	}
	return 0;
}

void glide_ended(int pid);
void glide_ended(int pid)
{
	if (owner >= 0 && owner == pid) {
		owner = -1;
		fb_again();
	}
}
#endif
