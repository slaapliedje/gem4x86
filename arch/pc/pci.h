/* The PCI bus: configuration space, the devices found at start-up, and the
 * Atari clones' PCI BIOS on top (cookie _PCI). */
#ifndef PC_PCI_H
#define PC_PCI_H

#include <tos/types.h>

struct pcidev {
	UBYTE bus, dev, fn;
	UBYTE irq;                          /* interrupt line as the BIOS set it, 0xFF none */
	UWORD vendor, device;
	ULONG class;                        /* class, subclass, programming interface */
};

#define PCI_COMMAND     0x04
#define PCI_CMD_IO      0x0001
#define PCI_CMD_MEM     0x0002
#define PCI_CMD_MASTER  0x0004

void pci_init(void);                    /* scan the buses; prints what is there */
int pci_count(void);
struct pcidev *pci_dev(int i);
/* the n-th device (from 0) whose class matches under mask, or NULL */
struct pcidev *pci_class(ULONG class, ULONG mask, int n);

ULONG pci_read32(const struct pcidev *d, int reg);
UWORD pci_read16(const struct pcidev *d, int reg);
UBYTE pci_read8(const struct pcidev *d, int reg);
void pci_write32(const struct pcidev *d, int reg, ULONG v);
void pci_write16(const struct pcidev *d, int reg, UWORD v);
void pci_write8(const struct pcidev *d, int reg, UBYTE v);

/* A base address register: its address, 0 if unused or above 4 GB. */
ULONG pci_bar(const struct pcidev *d, int n, bool *io, ULONG *size);
void pci_enable(const struct pcidev *d, UWORD cmd);     /* set bits in the command register */

/* Map a device's registers for the kernel, uncached (arch/pc/mmu.c). */
volatile void *mmu_map_io(ULONG a, ULONG len);

#endif
