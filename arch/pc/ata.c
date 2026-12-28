/* ATA (IDE) disks: what every PC from the 486 on has, and what QEMU's
 * -drive if=ide gives. Units register as hda, hdb, ... in the order primary
 * master, primary slave, secondary master, secondary slave.
 *
 * With a bus master controller on PCI (PIIX and later) the controller moves
 * the data; the PC's BIOS has set the drive's and the controller's timing,
 * and a drive for which it chose no DMA mode stays in PIO, as does every
 * drive with the boot word "nodma" and one after four DMA errors. All polled. */
#include <tos/disk.h>
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/panic.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "io.h"
#include "pci.h"

/* GEMDOS reads and writes whole sectors straight to and from the caller's
 * buffer, which may be at an odd address (an Fread into a byte array). The
 * CPU does unaligned word moves; this type tells the compiler (and UBSan). */
typedef UWORD __attribute__((aligned(1))) uword_u;

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

struct prd { ULONG addr; UWORD bytes, last; };

struct ata {
	UWORD io, ctl;
	UWORD bm;                           /* bus master registers, 0 none */
	UBYTE slave, bad;                       /* bad: DMA errors so far */
	bool dma, lba48;
	volatile bool busy, dirty;          /* a command under way; written since the last flush */
	UBYTE heads, spt;                   /* no LBA (before about 1994): cylinders, heads, sectors */
	struct prd *prd;
};

static struct ata atas[4];
static struct blkdev units[4];
static struct prd prds[2][4] __attribute__((aligned(64)));
static const char *const names[4] = { "hda", "hdb", "hdc", "hdd" };

static void delay400(const struct ata *a)
{
	for (int i = 0; i < 4; i++)
		(void)inb(a->ctl);
}

static int wait_ready(const struct ata *a, bool drq)
{
	ULONG t0 = sv.hz_200;
	for (;;) {
		UBYTE st = inb(a->io + 7);
		if (!(st & ST_BSY)) {
			if (st & (ST_ERR | ST_DF))
				return -1;
			if (!drq || (st & ST_DRQ))
				return 0;
		}
		if (sv.hz_200 - t0 > 10 * 200)  /* 10 s: a disk that has to spin up */
			return -2;
	}
}

/* The drive, ready for a command. An error may still show from the one before, perhaps to the
 * channel's other drive (which need not exist): that is no reason not to begin. On a MacBook
 * (Nvidia MCP79) every read failed over what atapi_probe had left behind. */
static bool idle(const struct ata *a)
{
	ULONG t0 = sv.hz_200;
	outb(a->io + 6, (UBYTE)((a->heads ? 0xA0 : 0xE0) | a->slave << 4));
	delay400(a);
	while (inb(a->io + 7) & (ST_BSY | ST_DRQ))
		if (sv.hz_200 - t0 > 10 * 200)
			return false;
	return true;
}

/* Address and count (1 to 128); true if the command is to be the 48-bit one. */
static bool select_lba(const struct ata *a, ULONG lba, UBYTE count)
{
	bool ext = a->lba48 && lba + count > 0x0FFFFFFFu;
	if (a->heads) {
		ULONG track = lba / a->spt;
		outb(a->io + 6, (UBYTE)(0xA0u | (ULONG)a->slave << 4 | track % a->heads));
		delay400(a);
		outb(a->io + 2, count);
		outb(a->io + 3, (UBYTE)(lba % a->spt + 1));
		outb(a->io + 4, (UBYTE)(track / a->heads));
		outb(a->io + 5, (UBYTE)(track / a->heads >> 8));
		return false;
	}
	outb(a->io + 6, (UBYTE)(0xE0u | (ULONG)a->slave << 4 | (ext ? 0 : (lba >> 24) & 0x0Fu)));
	delay400(a);
	if (ext) {                          /* the high bytes first */
		outb(a->io + 2, 0);
		outb(a->io + 3, (UBYTE)(lba >> 24));
		outb(a->io + 4, 0);
		outb(a->io + 5, 0);
	}
	outb(a->io + 2, count);
	outb(a->io + 3, (UBYTE)lba);
	outb(a->io + 4, (UBYTE)(lba >> 8));
	outb(a->io + 5, (UBYTE)(lba >> 16));
	return ext;
}

/* n sectors (at most 64 KB) by the bus master; false: do it with PIO. */
static bool dma(struct ata *a, bool write, ULONG lba, UBYTE n, ULONG buf)
{
	ULONG bytes = (ULONG)n * 512;
	int k = 0;
	while (bytes) {                         /* pieces that stay within 64 KB */
		ULONG room = 0x10000 - (buf & 0xFFFF), part = bytes > room ? room : bytes;
		a->prd[k++] = (struct prd){ buf, (UWORD)part, 0 };
		buf += part;
		bytes -= part;
	}
	a->prd[k - 1].last = 0x8000;
	__asm__ volatile("" : : : "memory");
	outb(a->bm, 0);                         /* stop */
	outl((UWORD)(a->bm + 4), (ULONG)(uintptr_t)a->prd);
	outb((UWORD)(a->bm + 2), (UBYTE)(inb((UWORD)(a->bm + 2)) | 6));    /* clear error and interrupt */
	outb(a->ctl, 0);                        /* its interrupt line, which the controller watches (the CPU doesn't listen) */
	bool ext = select_lba(a, lba, n);
	outb(a->io + 7, write ? (ext ? 0x35 : 0xCA) : (ext ? 0x25 : 0xC8));
	outb(a->bm, write ? 1 : 9);             /* go */

	/* The drive's own registers are left alone until it is done: reading them in the middle of an
	 * Ultra DMA burst stopped the transfer on a real ALi M5229. Emulators don't mind. */
	ULONG t0 = sv.hz_200;
	UBYTE st, drive;
	do {
		__asm__ volatile("pause");
		st = inb((UWORD)(a->bm + 2));
	} while (!(st & 6) && sv.hz_200 - t0 <= 10 * 200);
	outb(a->bm, 0);
	__asm__ volatile("" : : : "memory");
	delay400(a);
	for (t0 = sv.hz_200; (drive = inb(a->io + 7)) & (ST_BSY | ST_DRQ) && sv.hz_200 - t0 <= 20;)
		;
	outb((UWORD)(a->bm + 2), (UBYTE)(st | 6));
	outb(a->ctl, 0x02);
	if ((st & 6) == 4 && !(drive & (ST_BSY | ST_DRQ | ST_ERR | ST_DF)))
		return true;
	kprintf("ata: DMA %s of %d at sector %lu failed: controller %02x, drive %02x, error %02x%s\n", write ? "write" : "read", n, lba,
	        st, drive, inb(a->io + 1), ++a->bad < 4 ? "" : "; PIO from here on");
	a->dma = a->bad < 4;
	outb(a->ctl, 0x06);                     /* reset the channel */
	delay400(a);
	outb(a->ctl, 0x02);
	delay400(a);
	(void)wait_ready(a, false);
	return false;
}

static LONG xfer(struct ata *a, bool write, ULONG lba, UWORD count, UBYTE *buf)
{
	while (count) {
		UBYTE n = count > 128 ? 128 : (UBYTE)count;
		if (!idle(a)) {
			if (a->bad < 100) {
				a->bad = 100;
				kprintf("ata: the drive stays busy: status %02x, error %02x\n", inb(a->io + 7), inb(a->io + 1));
			}
			return EDRVNR;
		}
		if (!(a->dma && !((uintptr_t)buf & 1) && dma(a, write, lba, n, (ULONG)(uintptr_t)buf))) {
			uword_u *p = (uword_u *)(void *)buf;
			bool ext = select_lba(a, lba, n);
			outb(a->io + 7, write ? (ext ? 0x34 : 0x30) : (ext ? 0x24 : 0x20));
			for (int s = 0; s < n; s++) {
				if (wait_ready(a, true))
					return write ? EWRITF : EREADF;
				for (int i = 0; i < 256; i++, p++)
					if (write)
						outw(a->io, *p);
					else
						*p = inw(a->io);
			}
		}
		lba += n;
		buf += (ULONG)n * 512;
		count = (UWORD)(count - n);
	}
	return E_OK;
}

/* the caches of the disks written to (not in the middle of a command: a restart
 * from the keyboard's interrupt) */
static void ata_flush(void)
{
	for (int i = 0; i < 4; i++) {
		struct ata *a = &atas[i];
		if (!a->dirty || a->busy || atas[i ^ 1].busy)
			continue;
		a->dirty = false;
		outb(a->io + 6, (UBYTE)(0xE0 | a->slave << 4));
		delay400(a);
		for (long n = 0; n < 5000000 && (inb(a->io + 7) & ST_BSY); n++)
			;                               /* (5 s; the clock may stand still) */
		outb(a->io + 7, 0xE7);              /* CACHE FLUSH (old drives refuse it) */
		delay400(a);
		for (long n = 0; n < 5000000 && (inb(a->io + 7) & ST_BSY); n++)
			;
	}
}

static LONG ata_read(struct blkdev *d, ULONG lba, UWORD count, void *buf)
{
	struct ata *a = d->priv;
	a->busy = true;
	LONG r = xfer(a, false, lba, count, buf);
	a->busy = false;
	return r;
}

static LONG ata_write(struct blkdev *d, ULONG lba, UWORD count, const void *buf)
{
	struct ata *a = d->priv;
	a->busy = true;
	LONG r = xfer(a, true, lba, count, (UBYTE *)(uintptr_t)buf);
	if (r >= 0 && wait_ready(a, false))
		r = EWRITF;
	a->busy = false;
	a->dirty = true;
	disk_dirty();
	return r;
}

static bool identify(struct ata *a, ULONG *sectors)
{
	outb(a->ctl, 0x02);                     /* nIEN: we poll */
	outb(a->io + 6, (UBYTE)(0xA0 | a->slave << 4));
	delay400(a);
	if (inb(a->io + 7) == 0xFF)
		return false;                       /* floating bus: no controller */
	outb(a->io + 2, 0);
	outb(a->io + 3, 0);
	outb(a->io + 4, 0);
	outb(a->io + 5, 0);
	outb(a->io + 7, 0xEC);                  /* IDENTIFY DEVICE */
	delay400(a);
	if (inb(a->io + 7) == 0)
		return false;
	ULONG t0 = sv.hz_200;
	while (inb(a->io + 7) & ST_BSY)
		if (sv.hz_200 - t0 > 200u)
			return false;
	if (inb(a->io + 4) || inb(a->io + 5))
		return false;                       /* ATAPI or SATA signature: not a disk */
	if (wait_ready(a, true))
		return false;
	UWORD id[256];
	for (int i = 0; i < 256; i++)
		id[i] = inw(a->io);
	if (!(id[49] & 0x0200)) {
		if (!id[1] || !id[3] || id[3] > 16 || !id[6] || id[6] > 63)
			return false;
		a->heads = (UBYTE)id[3];
		a->spt = (UBYTE)id[6];
		*sectors = (ULONG)id[1] * id[3] * id[6];
		outb(a->io + 2, a->spt);            /* tell it which geometry we count in */
		outb(a->io + 6, (UBYTE)(0xA0u | (ULONG)a->slave << 4 | (a->heads - 1u)));
		outb(a->io + 7, 0x91);              /* INITIALIZE DEVICE PARAMETERS */
		delay400(a);
		(void)wait_ready(a, false);
		return true;
	}
	*sectors = (ULONG)id[60] | (ULONG)id[61] << 16;
	if ((id[83] & 0xC400) == 0x4400) {      /* 48-bit addresses */
		a->lba48 = true;
		if (id[102] || id[103])
			*sectors = 0xFFFFFFFFu;
		else if (id[100] || id[101])
			*sectors = (ULONG)id[100] | (ULONG)id[101] << 16;
	}
	/* a DMA mode is chosen: multiword, or (words 53 and 88) Ultra DMA */
	a->dma = a->bm && (id[49] & 0x0100) && ((id[63] & 0x0700) || ((id[53] & 4) && (id[88] & 0xFF00)));
	return *sectors != 0;
}

bool atapi_probe(UWORD i, UWORD k, int slave);  /* atapi.c */
void ata_init(void);
void ata_init(void)
{
	UWORD io[2] = { 0x1F0, 0x170 }, ctl[2] = { 0x3F6, 0x376 }, bm[2] = { 0, 0 };
	struct pcidev *d = pci_class(0x010100, 0xFFFF00, 0);

	if (d) {
		ULONG pi = d->class & 0xFF;
		for (int c = 0; c < 2; c++)         /* native mode: at addresses of its own */
			if (pi & (1u << 2 * c)) {
				bool x;
				ULONG a = pci_bar(d, 2 * c, &x, NULL), b = pci_bar(d, 2 * c + 1, &x, NULL);
				if (a && b) {
					io[c] = (UWORD)a;
					ctl[c] = (UWORD)(b + 2);
				}
			}
		bool isio;
		ULONG b = pci_bar(d, 4, &isio, NULL);
		if ((pi & 0x80) && b && isio && !cmdline_has("nodma")) {
			pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);
			bm[0] = (UWORD)b;
			bm[1] = (UWORD)(b + 8);
		}
	}
	for (int i = 0; i < 4; i++) {
		int c = i / 2;
		atas[i] = (struct ata){ io[c], ctl[c], bm[c], (UBYTE)(i & 1), 0, false, false, false, false, 0, 0, prds[c] };
		ULONG n;
		if (!identify(&atas[i], &n)) {
			if (!cmdline_has("nocd"))
				(void)atapi_probe(io[c], ctl[c], i & 1);
			continue;
		}
		kprintf("%s: IDE disk, %lu MB, %s\n", names[i], n / 2048, atas[i].dma ? "DMA" : atas[i].heads ? "PIO, no LBA" : "PIO");
		if (atas[i].dma) {              /* does DMA bring what PIO brings? */
			static UBYTE one[512] __attribute__((aligned(16))), two[512] __attribute__((aligned(16)));
			atas[i].dma = false;
			LONG r = xfer(&atas[i], false, 0, 1, one);
			atas[i].dma = true;
			for (int k = 0; k < 512; k++)
				two[k] = (UBYTE)~one[k];
			if (r == E_OK && xfer(&atas[i], false, 0, 1, two) == E_OK && memcmp(one, two, 512)) {
				atas[i].dma = false;
				kprintf("%s: DMA brings wrong data: PIO instead\n", names[i]);
			} else if (r != E_OK)
				kprintf("%s: sector 0 can't be read (%ld): status %02x, error %02x\n", names[i], r, inb(atas[i].io + 7), inb(atas[i].io + 1));
		}
		disk_flusher(ata_flush);
		units[i] = (struct blkdev){ names[i], n, ata_read, ata_write, &atas[i] };
		disk_register(&units[i]);
	}
}
