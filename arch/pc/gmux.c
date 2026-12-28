/* MacBook Pros with two graphics chips: the gmux, a chip at ports 700h to 7FFh, connects the panel to one of them
 * and can cut the fast one's power (as Linux's apple-gmux names it). Which one the computer starts with is the
 * firmware's setting (tools/efi/gpu.c). If it is the slow one, the fast one is of no use to us and is
 * switched off, unless the boot word "bothgpus" is there. */
#include <tos/types.h>
#include <tos/fb.h>
#include <tos/kprintf.h>
#include <tos/arch.h>
#include <tos/panic.h>
#include "io.h"
#include "pci.h"

#define DISPLAY 0x710                   /* 2 the slow one, 3 the fast one */
#define POWER   0x750                   /* the fast one's: 3 on, 0 off; 1 before either */

/* the kind that is part of the chipset or the processor: Nvidia's 9400M (MCP79), Intel's */
static bool built_in(const struct pcidev *d)
{
	return d->vendor == 0x8086 || (d->vendor == 0x10DE && d->device >= 0x0860 && d->device <= 0x087F);
}

void gmux_init(void);
void gmux_init(void)
{
	UBYTE a = inb(0x704), b = inb(0x705), c = inb(0x706), shown = inb(DISPLAY);
	ULONG at = (ULONG)(uintptr_t)fb.base;
	struct pcidev *fast = NULL, *slow = NULL, *d;
	int chips = 0;
	bool ours = false;

	for (int i = 0; (d = pci_class(0x030000, 0xFF0000, i)) != NULL; i++) {
		bool here = false, io;
		chips++;
		for (int k = 0; k < 6; k++) {
			ULONG size = 0, base = pci_bar(d, k, &io, &size);
			if (base && !io && at >= base && at - base < size)
				here = true;
		}
		if (built_in(d)) {
			slow = d;
			ours = here;
		} else
			fast = d;
	}
	if (a == 0xFF || (a | b | c) == 0 || chips != 2)
		return;                         /* no such thing here */
	kprintf("gmux %d.%d.%d: the display is on the %s graphics chip\n", a, b, c, shown == 2 ? "slow" : shown == 3 ? "fast" : "unknown");
	/* only if the switch says so and the picture is in the slow one's own memory window */
	if (shown != 2 || !fast || !slow || cmdline_has("bothgpus"))
		return;
	if (!ours) {
		kprintf("gmux: the picture at %08lx is not the slow one's: both stay on\n", at);
		return;
	}
	pci_write16(fast, PCI_COMMAND, 0);
	outb(POWER, 1);
	outb(POWER, 0);
	kprintf("gmux: the fast one (%04x:%04x) is switched off\n", fast->vendor, fast->device);
}
