/* SATA disks on an AHCI controller (PCs from about 2005 on, in the BIOS's
 * AHCI mode). One command at a time, polled; the controller moves the data
 * itself. Memory is mapped 1:1, so a buffer's address is the bus's too. */
#include <tos/disk.h>
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "pci.h"

#define NDISK 8

/* controller */
#define H_CAP2  0x24
#define H_GHC   0x04
#define H_PI    0x0C
#define H_BOHC  0x28
/* port, from 0x100 + 0x80 * port */
#define P_CLB   0x00
#define P_CLBU  0x04
#define P_FB    0x08
#define P_FBU   0x0C
#define P_IS    0x10
#define P_IE    0x14
#define P_CMD   0x18
#define P_TFD   0x20
#define P_SIG   0x24
#define P_SSTS  0x28
#define P_SERR  0x30
#define P_CI    0x38
#define CMD_ST  0x0001u
#define CMD_FRE 0x0010u
#define CMD_FR  0x4000u
#define CMD_CR  0x8000u

struct prd { ULONG addr, addr_hi, zero, count; };
struct table {                          /* a command: what goes to the disk, and where the data is */
	UBYTE fis[64], atapi[16], pad[48];
	struct prd prd[8];
};
struct portmem {                        /* what the controller reads and writes, 4 KB a port */
	ULONG list[32][8];                  /* 1 KB aligned */
	UBYTE fis[256];                     /* 256 aligned */
	struct table table;                 /* 128 aligned */
	UBYTE fill[4096 - 1024 - 256 - sizeof(struct table)];
};
static struct portmem mem[NDISK] __attribute__((aligned(4096)));
static UBYTE bounce[64 * 1024] __attribute__((aligned(4096)));

struct sata { volatile UBYTE *port; struct portmem *m; volatile bool busy, dirty; };
static struct sata satas[NDISK];
static struct blkdev units[NDISK];
static char names[NDISK][4];
static int ndisks;

static ULONG rd(volatile UBYTE *b, ULONG r) { return *(volatile ULONG *)(volatile void *)(b + r); }
static void wr(volatile UBYTE *b, ULONG r, ULONG v) { *(volatile ULONG *)(volatile void *)(b + r) = v; }

static bool wait_clear(volatile UBYTE *b, ULONG r, ULONG bits, ULONG ticks)
{
	ULONG t0 = sv.hz_200;
	while (rd(b, r) & bits) {
		if (sv.hz_200 - t0 > ticks)
			return false;
		__asm__ volatile("pause");
	}
	return true;
}

static void stop(volatile UBYTE *p)
{
	wr(p, P_CMD, rd(p, P_CMD) & ~CMD_ST);
	(void)wait_clear(p, P_CMD, CMD_CR, 100);
	wr(p, P_CMD, rd(p, P_CMD) & ~CMD_FRE);
	(void)wait_clear(p, P_CMD, CMD_FR, 100);
}

static bool start(volatile UBYTE *p)
{
	wr(p, P_SERR, 0xFFFFFFFFu);
	wr(p, P_IS, 0xFFFFFFFFu);
	wr(p, P_CMD, rd(p, P_CMD) | CMD_FRE | 0x6);     /* spun up, powered */
	if (!wait_clear(p, P_TFD, 0x88, 5 * 200))       /* busy or data request */
		return false;
	wr(p, P_CMD, rd(p, P_CMD) | CMD_ST);
	return true;
}

/* One ATA command, with count sectors to or from buf (even address). */
static bool command(struct sata *s, UBYTE cmd, ULONG lba, ULONG count, void *buf, bool write)
{
	struct table *t = &s->m->table;
	ULONG bytes = count * 512, a = (ULONG)(uintptr_t)buf;
	int n = 0;

	memset(t, 0, sizeof *t);
	while (bytes) {
		ULONG k = bytes > 0x400000 ? 0x400000 : bytes;
		t->prd[n++] = (struct prd){ a, 0, 0, k - 1 };
		a += k;
		bytes -= k;
	}
	const UBYTE fis[16] = { 0x27, 0x80, cmd, 0, (UBYTE)lba, (UBYTE)(lba >> 8), (UBYTE)(lba >> 16), 0x40,
	                        (UBYTE)(lba >> 24), 0, 0, 0, (UBYTE)count, (UBYTE)(count >> 8), 0, 0 };
	memcpy(t->fis, fis, sizeof fis);
	s->m->list[0][0] = 5u | (write ? 0x40u : 0) | (ULONG)n << 16;
	s->m->list[0][1] = 0;
	s->m->list[0][2] = (ULONG)(uintptr_t)t;
	s->m->list[0][3] = 0;
	wr(s->port, P_IS, 0xFFFFFFFFu);
	__asm__ volatile("" : : : "memory");
	wr(s->port, P_CI, 1);

	ULONG t0 = sv.hz_200;
	while (rd(s->port, P_CI) & 1) {
		if ((rd(s->port, P_IS) & 0x78000000u) || sv.hz_200 - t0 > 30 * 200)
			break;                      /* an error, or 30 s */
		__asm__ volatile("pause");
	}
	__asm__ volatile("" : : : "memory");
	if (!(rd(s->port, P_CI) & 1) && !(rd(s->port, P_TFD) & 0x21) && !(rd(s->port, P_IS) & 0x78000000u))
		return true;
	stop(s->port);
	(void)start(s->port);
	return false;
}

static LONG xfer(struct sata *s, bool write, ULONG lba, ULONG count, UBYTE *buf)
{
	bool odd = (uintptr_t)buf & 1;          /* the controller moves words */
	ULONG most = odd ? sizeof bounce / 512 : 0x4000;
	while (count) {
		ULONG n = count > most ? most : count;
		if (odd && write)
			memcpy(bounce, buf, n * 512);
		if (!command(s, write ? 0x35 : 0x25, lba, n, odd ? bounce : buf, write))
			return write ? EWRITF : EREADF;
		if (odd && !write)
			memcpy(buf, bounce, n * 512);
		lba += n;
		count -= n;
		buf += n * 512;
	}
	return E_OK;
}

static void ahci_flush(void)
{
	bool busy = false;                      /* (they share the bounce buffer) */
	for (int i = 0; i < ndisks; i++)
		busy |= satas[i].busy;
	for (int i = 0; i < ndisks && !busy; i++)
		if (satas[i].dirty) {
			satas[i].dirty = false;
			(void)command(&satas[i], 0xEA, 0, 0, NULL, false);     /* FLUSH CACHE EXT */
		}
}

static LONG ahci_read(struct blkdev *d, ULONG lba, UWORD count, void *buf)
{
	struct sata *s = d->priv;
	s->busy = true;
	LONG r = xfer(s, false, lba, count, buf);
	s->busy = false;
	return r;
}

static LONG ahci_write(struct blkdev *d, ULONG lba, UWORD count, const void *buf)
{
	struct sata *s = d->priv;
	s->busy = true;
	LONG r = xfer(s, true, lba, count, (UBYTE *)(uintptr_t)buf);
	s->busy = false;
	s->dirty = true;
	disk_dirty();
	return r;
}

static void add_port(volatile UBYTE *p, int port)
{
	ULONG t0 = sv.hz_200;
	if (!(rd(p, P_SSTS) & 0xF))
		return;                             /* nothing plugged in */
	while ((rd(p, P_SSTS) & 0xF) != 3)      /* the link is coming up */
		if (sv.hz_200 - t0 > 200u)
			return;
	if (ndisks == NDISK)
		return;
	struct sata *s = &satas[ndisks];
	*s = (struct sata){ p, &mem[ndisks], false, false };
	disk_flusher(ahci_flush);
	stop(p);
	memset(s->m, 0, sizeof *s->m);
	wr(p, P_IE, 0);
	wr(p, P_CLB, (ULONG)(uintptr_t)s->m->list);
	wr(p, P_CLBU, 0);
	wr(p, P_FB, (ULONG)(uintptr_t)s->m->fis);
	wr(p, P_FBU, 0);
	if (!start(p) || rd(p, P_SIG) != 0x00000101u)
		return;                             /* a CD drive or a port multiplier */

	UWORD *id = (UWORD *)(void *)bounce;
	if (!command(s, 0xEC, 0, 1, id, false))
		return;
	ULONG n = (ULONG)id[60] | (ULONG)id[61] << 16;
	if (!(id[83] & 0x0400))
		return;                             /* no 48-bit addresses: no SATA disk lacks them */
	n = id[102] || id[103] ? 0xFFFFFFFFu : (ULONG)id[100] | (ULONG)id[101] << 16;
	names[ndisks][0] = 's';
	names[ndisks][1] = 'd';
	names[ndisks][2] = (char)('a' + ndisks);
	units[ndisks] = (struct blkdev){ names[ndisks], n, ahci_read, ahci_write, s };
	kprintf("%s: SATA port %d, %lu MB\n", names[ndisks], port, n / 2048);
	disk_register(&units[ndisks++]);
}

void ahci_init(void);
void ahci_init(void)
{
	struct pcidev *d;
	for (int i = 0; (d = pci_class(0x010601, 0xFFFFFF, i)) != NULL; i++) {
		ULONG a = pci_bar(d, 5, NULL, NULL);
		volatile UBYTE *h = a ? mmu_map_io(a, 0x1100) : NULL;
		if (!h)
			continue;
		pci_enable(d, PCI_CMD_MEM | PCI_CMD_MASTER);
		if (rd(h, H_CAP2) & 1) {            /* take it from the PC's BIOS */
			wr(h, H_BOHC, rd(h, H_BOHC) | 2);
			(void)wait_clear(h, H_BOHC, 1, 2 * 200);
		}
		wr(h, H_GHC, (rd(h, H_GHC) | 0x80000000u) & ~2u);       /* AHCI mode, no interrupts */
		ULONG ports = rd(h, H_PI);
		for (int p = 0; p < 32; p++)
			if (ports & 1u << p)
				add_port(h + 0x100 + 0x80 * p, p);
	}
}
