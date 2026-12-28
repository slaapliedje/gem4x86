/* The floppy controller (8272A and its successors), DMA channel 2, IRQ 6: A: and
 * B: as the CMOS lists them. Also for a Gotek, which behaves as such a drive.
 *
 * The first read of a new disk finds the data rate, and its boot sector says how
 * many sectors and sides there are: 360 KB to 2.88 MB, and the ST's 10 or 11
 * sectors a track. The change line (DIR, bit 7) tells GEMDOS of a new disk. */
#include <tos/disk.h>
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/panic.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "io.h"

#define DOR  0x3F2
#define MSR  0x3F4
#define FIFO 0x3F5
#define DIR  0x3F7                      /* read; the data rate when written */

#define EWRPRO -13

extern void (*pc_irq_handler[16])(void);
void pc_irq_unmask(int irq);
void *dma_alloc(ULONG bytes);           /* pc.c: below 1 MB */
void fdc_init(void);
void fdc_tick(void);

struct drv {
	UBYTE type;                     /* CMOS: 1 360K, 2 1.2M, 3 720K, 4 1.44M, 5 and 6 2.88M; 0 none */
	bool known;                     /* the disk's format is, below */
	bool changed;                   /* and GEMDOS hasn't been told of it */
	UBYTE rate, spt, heads, dstep;  /* dstep: a 40 track disk in an 80 track drive */
	WORD cyl;                       /* where the head is; -1 unknown */
	ULONG used;                     /* hz_200 of the last good access */
	struct blkdev dev;
};
static struct drv drv[2];
static UBYTE *buf;                      /* a track of 36 sectors */
static volatile bool irq;
static bool ready;                      /* the controller has been reset */
static volatile bool busy;
static UBYTE dor;                       /* what DOR has */
static ULONG motor_at;                  /* when the motor was last needed, */
static ULONG motor_on;                  /* and when it was switched on */

static void fdc_irq(void) { irq = true; }

static bool wait_irq(ULONG ticks)
{
	ULONG t = sv.hz_200;
	while (!irq)
		if (sv.hz_200 - t > ticks)
			return false;
	return true;
}

static void ms(ULONG n)
{
	ULONG t = sv.hz_200, w = n / 5 + 1;
	while (sv.hz_200 - t <= w)
		;
}

static bool out(UBYTE v)
{
	ULONG t = sv.hz_200;
	UBYTE m;
	while (((m = inb(MSR)) & 0xC0) != 0x80)
		if (sv.hz_200 - t > 20)
			return false;
	outb(FIFO, v);
	return true;
}

static int in(void)
{
	ULONG t = sv.hz_200;
	while ((inb(MSR) & 0xC0) != 0xC0)
		if (sv.hz_200 - t > 20)
			return -1;
	return inb(FIFO);
}

static int sense(int *cyl)              /* st0 of a finished seek */
{
	if (!out(0x08))
		return -1;
	int s = in();
	if (s < 0 || s == 0x80)
		return -1;
	*cyl = in();
	return s;
}

static bool reset(void)
{
	int c;
	irq = false;
	outb(DOR, 0);
	ms(1);
	dor = 0x0C;
	outb(DOR, dor);
	if (!wait_irq(60))
		return false;
	for (int i = 0; i < 4; i++)
		(void)sense(&c);
	if (!out(0x03) || !out(0xDF) || !out(0x02))     /* step 3 ms, load 2 ms, DMA */
		return false;
	drv[0].cyl = drv[1].cyl = -1;
	return ready = true;
}

/* Ready for a command? If not, a reset: on an ALi M1543 the controller had
 * stopped answering between the start and the first use. */
static bool awake(void)
{
	if (ready && (inb(MSR) & 0xD0) == 0x80)
		return true;
	return reset();
}

static void select(int u, bool spin)
{
	UBYTE want = (UBYTE)(0x0C | u | (0x10 << u));
	motor_at = sv.hz_200;
	if (dor != want) {
		if (!(dor & (0x10 << u)))
			motor_on = sv.hz_200;
		dor = want;
		outb(DOR, dor);
	}
	while (spin && sv.hz_200 - motor_on < 100)      /* up to speed? look() doesn't wait for it */
		;
}

static bool seek(int u, int cyl, int head)
{
	struct drv *d = &drv[u];
	int c = -1, s;
	if (d->cyl < 0) {                       /* find track 0: 77 steps at a time, from 255 perhaps */
		for (int i = 0; i < 4; i++) {
			irq = false;
			if (!out(0x07) || !out((UBYTE)u) || !wait_irq(600))
				return ready = false;
			s = sense(&c);
			if (s >= 0 && !(s & 0xD0) && c == 0) {
				d->cyl = 0;
				break;
			}
		}
		if (d->cyl < 0)
			return false;
	}
	if (d->cyl == cyl)
		return true;
	irq = false;
	if (!out(0x0F) || !out((UBYTE)(head << 2 | u)) || !out((UBYTE)cyl) || !wait_irq(600))
		return ready = false;
	s = sense(&c);
	if (s < 0 || (s & 0xC0) || c != cyl) {
		d->cyl = -1;
		return false;
	}
	d->cyl = (WORD)cyl;
	ms(15);
	return true;
}

static void dma(bool to_card, ULONG n)
{
	ULONG a = (ULONG)(uintptr_t)buf;
	n--;
	ULONG s = arch_irq_save();              /* the sound's tick uses this chip too */
	outb(0x0A, 6);
	outb(0x0C, 0);
	outb(0x0B, to_card ? 0x4A : 0x46);
	outb(0x04, (UBYTE)a);
	outb(0x04, (UBYTE)(a >> 8));
	outb(0x81, (UBYTE)(a >> 16));
	outb(0x05, (UBYTE)n);
	outb(0x05, (UBYTE)(n >> 8));
	outb(0x0A, 2);
	arch_irq_restore(s);
}

static LONG result(void)
{
	int r[7];
	for (int i = 0; i < 7; i++)
		if ((r[i] = in()) < 0) {
			ready = false;
			return EDRVNR;
		}
	if (!(r[0] & 0xC0))
		return E_OK;
	if (r[1] & 0x02)
		return EWRPRO;
	if (r[1] & 0x20)
		return -4;                      /* CRC */
	if (r[1] & 0x05 || r[2] & 0x01)
		return ESECNF;
	return EDRVNR;
}

/* one command's sectors, on one side of one track, through buf */
static LONG track(int u, bool write, int cyl, int head, int sec, int n)
{
	struct drv *d = &drv[u];
	outb(DIR, d->rate);
	if (!seek(u, cyl << d->dstep, head))
		return EDRVNR;
	dma(write, (ULONG)n * 512);
	irq = false;
	static const UBYTE gap[4] = { 0x1B, 0x2A, 0x1B, 0x1B };
	const UBYTE c[9] = { write ? 0x45 : 0x46, (UBYTE)(head << 2 | u), (UBYTE)cyl, (UBYTE)head, (UBYTE)sec, 2,
	                     (UBYTE)(sec + n - 1), gap[d->rate], 0xFF };
	for (int i = 0; i < 9; i++)
		if (!out(c[i])) {
			ready = false;
			return EDRVNR;
		}
	if (!wait_irq(400)) {                   /* no disk turns there */
		ready = false;
		return EDRVNR;
	}
	return result();
}

static LONG retry(int u, bool write, int cyl, int head, int sec, int n)
{
	LONG r = EDRVNR;
	for (int i = 0; i < (cyl < 254 ? 3 : 1); i++) {
		if (!awake())
			return EDRVNR;
		select(u, true);
		r = track(u, write, cyl, head, sec, n);
		if (r == E_OK || r == EWRPRO)
			break;
		if (cyl < 254)                  /* a Gotek would leave its direct access, and forget its place */
			drv[u].cyl = -1;
	}
	motor_at = sv.hz_200;
	return r;
}

static UWORD le16(const UBYTE *p) { return (UWORD)(p[0] | p[1] << 8); }

/* Has the disk been changed? Looks at the drive, unless it was read just now. */
static void look(int u)
{
	struct drv *d = &drv[u];
	if (d->known && sv.hz_200 - d->used < 100)
		return;
	if (!awake())
		return;
	select(u, false);
	for (int i = 0; i < 20; i++)            /* about a microsecond each */
		(void)inb(0x80);
	if (!(inb(DIR) & 0x80))
		return;
	d->known = false;
	d->changed = true;
}

static LONG format_of(int u)            /* a new disk: rate, sectors, sides */
{
	struct drv *d = &drv[u];
	static const UBYTE rates[7][4] = { { 9 }, { 2, 9 }, { 0, 1, 2, 9 }, { 2, 9 }, { 0, 2, 9 }, { 3, 0, 2, 9 }, { 3, 0, 2, 9 } };
	LONG r = EDRVNR;
	if (!awake())
		return EDRVNR;
	select(u, true);
	if (inb(DIR) & 0x80) {                  /* the line goes up when the head moves over a disk */
		d->cyl = -1;
		if (!seek(u, 1, 0) || !seek(u, 0, 0) || (inb(DIR) & 0x80))
			return EDRVNR;                  /* none there */
	}
	d->dstep = 0;
	for (const UBYTE *p = rates[d->type]; *p != 9; p++) {
		d->rate = *p;
		if (!awake())
			return EDRVNR;
		select(u, true);
		r = track(u, false, 0, 0, 1, 1);
		if (r == E_OK)
			break;
	}
	if (r != E_OK)
		return r;
	UWORD spt = le16(buf + 0x18), heads = le16(buf + 0x1A), all = le16(buf + 0x13);
	if (spt < 8 || spt > 36 || heads < 1 || heads > 2 || all < 80 || all % (spt * heads)) {
		spt = d->rate == 3 ? 36 : d->rate ? 9 : d->type == 2 ? 15 : 18;
		heads = 2;
		all = (UWORD)(spt * 2 * (d->type == 1 ? 40 : 80));
	}
	d->spt = (UBYTE)spt;
	d->heads = (UBYTE)heads;
	d->dstep = d->type == 2 && all / (spt * heads) <= 42;
	d->dev.sectors = all;
	d->known = true;
	d->used = sv.hz_200;
	return E_OK;
}

static LONG io(struct blkdev *b, bool write, ULONG lba, UWORD count, UBYTE *p)
{
	struct drv *d = b->priv;
	int u = (int)(d - drv);
	LONG r = E_OK;
	busy = true;
	if (!d->known)
		r = format_of(u);
	while (r == E_OK && count) {
		ULONG t = lba / d->spt;
		int sec = (int)(lba % d->spt), n = d->spt - sec;
		if (n > count)
			n = count;
		if (lba >= d->dev.sectors) {
			r = ESECNF;
			break;
		}
		if (write)
			memcpy(buf, p, (ULONG)n * 512);
		r = retry(u, write, (int)(t / d->heads), (int)(t % d->heads), sec + 1, n);
		if (r == E_OK && !write)
			memcpy(p, buf, (ULONG)n * 512);
		lba += (ULONG)n;
		p += (ULONG)n * 512;
		count = (UWORD)(count - n);
		d->used = sv.hz_200;
	}
	if (r != E_OK && r != EWRPRO)
		d->known = false;
	busy = false;
	return r;
}

static LONG rd(struct blkdev *b, ULONG lba, UWORD n, void *p) { return io(b, false, lba, n, p); }
static LONG wr(struct blkdev *b, ULONG lba, UWORD n, const void *p) { return io(b, true, lba, n, (UBYTE *)(uintptr_t)p); }

/* For disk.c: another disk since the last flop_seen? */
bool flop_changed(int u)
{
	if (u < 0 || u > 1 || !drv[u].type)
		return false;
	busy = true;
	look(u);
	busy = false;
	return drv[u].changed;
}
void flop_seen(int u) { if (u >= 0 && u < 2) drv[u].changed = false; }

/* ---- the XBIOS calls: Floprd 8, Flopwr 9, Flopfmt 10, Flopver 19 ------------ */
static LONG format(int u, UBYTE *mem, const WORD *skew, int spt, int cyl, int head, int step, ULONG magic, UWORD virgin)
{
	struct drv *d = &drv[u];
	LONG r = EDRVNR;
	if (magic != 0x87654321 || spt < 1 || spt > 36 || cyl > 83 || head > 1)
		return ERROR;
	d->rate = spt > 21 ? 3 : spt > 11 ? 0 : 2;
	d->dstep = 0;
	d->known = false;
	d->changed = true;
	for (int k = 0; k < 2 && r != E_OK && r != EWRPRO; k++) {
		if (!awake())
			return EDRVNR;
		select(u, true);
		outb(DIR, d->rate);
		if (k)
			d->cyl = -1;
		if (!seek(u, cyl, head))
			continue;
		memset(buf, 0, (ULONG)spt * 4);
		for (int i = 0, at = 0; i < spt; i++) {         /* the sectors' numbers, in their order on the track */
			if (step == -1 && skew) {
				buf[4 * i + 2] = (UBYTE)skew[i];
			} else {
				while (buf[4 * at + 2])
					at = (at + 1) % spt;
				buf[4 * at + 2] = (UBYTE)(i + 1);
				at = (at + (step > 0 ? step : 1)) % spt;
			}
			buf[4 * i] = (UBYTE)cyl;
			buf[4 * i + 1] = (UBYTE)head;
			buf[4 * i + 3] = 2;
		}
		dma(true, (ULONG)spt * 4);
		irq = false;
		const UBYTE c[6] = { 0x4D, (UBYTE)(head << 2 | u), 2, (UBYTE)spt,
		                     spt > 21 ? 0x53 : spt > 18 ? 0x1C : spt > 11 ? 0x6C : spt > 10 ? 0x0A : spt > 9 ? 0x2E : 0x50, (UBYTE)(virgin >> 8) };
		bool sent = true;
		for (int i = 0; i < 6 && sent; i++)
			sent = out(c[i]);
		if (!sent || !wait_irq(400)) {
			ready = false;
			continue;
		}
		r = result();
	}
	if (r != E_OK)
		return r;
	for (int i = 0; i < spt; i++) {                 /* read it: the bad sectors' numbers */
		LONG v = track(u, false, cyl, head, i + 1, 1);
		if (v != E_OK) {
			if (mem) {
				((WORD *)(void *)mem)[0] = (WORD)(i + 1);
				((WORD *)(void *)mem)[1] = 0;
			}
			return EBADSF;
		}
	}
	if (mem)
		((WORD *)(void *)mem)[0] = 0;
	return E_OK;
}

bool flop_xbios(const LONG *a, LONG *res)
{
	int op = (WORD)a[0];
	if (op != 8 && op != 9 && op != 10 && op != 19)
		return false;
	int u = (WORD)a[3], sec = (WORD)a[4], cyl = (WORD)a[5], head = (WORD)a[6], n = (WORD)a[7];
	UBYTE *p = (UBYTE *)(uintptr_t)a[1];
	struct drv *d = &drv[u & 1];
	if (u < 0 || u > 1 || !d->type) {
		*res = EUNDEV;
		return true;
	}
	busy = true;
	if (op == 10) {
		*res = format(u, p, (const WORD *)(uintptr_t)a[2], sec, cyl, head, (WORD)a[7], (ULONG)a[8], (UWORD)a[9]);
	} else {
		LONG r = E_OK;
		/* Tracks 254 and 255 of a Gotek with FlashFloppy or an HxC emulator: its
		 * "direct access", sectors 0 to 8 (or more, if told so), by which a program looks at the USB stick
		 * and chooses an image. The real disk may be another one afterwards. */
		if (cyl == 254 || cyl == 255) {
			if (head || sec < 0 || n < 1 || sec + n > 36 || op == 19) {
				*res = ERROR;
			} else {
				d->rate = 2;
				d->dstep = 0;
				if (op == 9)
					memcpy(buf, p, (ULONG)n * 512);
				r = retry(u, op == 9, cyl, 0, sec, n);
				if (r == E_OK && op == 8)
					memcpy(p, buf, (ULONG)n * 512);
				*res = r;
			}
			d->known = false;
			d->changed = true;
			busy = false;
			return true;
		}
		look(u);
		if (!d->known)
			r = format_of(u);
		if (r == E_OK && (sec < 1 || n < 1 || n > 36 || sec + n > 37 || cyl < 0 || cyl > 83 || head < 0 || head > 1))
			r = ERROR;
		if (r == E_OK) {
			if (op == 9)
				memcpy(buf, p, (ULONG)n * 512);
			r = retry(u, op == 9, cyl, head, sec, n);
			d->used = sv.hz_200;
			if (r == E_OK && op == 8)
				memcpy(p, buf, (ULONG)n * 512);
			if (op == 9 && cyl == 0 && head == 0 && sec == 1)       /* a new boot sector: look again */
				d->known = false, d->changed = true;
		}
		if (op == 19 && r != ERROR && p) {
			((WORD *)(void *)p)[0] = r == E_OK ? 0 : (WORD)sec;
			((WORD *)(void *)p)[1] = 0;
		}
		*res = r;
	}
	busy = false;
	return true;
}

void fdc_tick(void)                     /* 200 Hz: the motor stops 3 s after the last use */
{
	if ((dor & 0x30) && !busy && sv.hz_200 - motor_at > 600) {
		dor &= 0x0F;
		outb(DOR, dor);
	}
}

void fdc_init(void)
{
	static const char *const what[7] = { "", "360 KB", "1.2 MB", "720 KB", "1.44 MB", "2.88 MB", "2.88 MB" };
	static const char *const names[2] = { "fd0", "fd1" };
	ULONG s = arch_irq_save();
	outb(0x70, 0x10);
	UBYTE t = inb(0x71);
	arch_irq_restore(s);
	UBYTE ty[2] = { (UBYTE)(t >> 4), (UBYTE)(t & 15) };
	if ((!ty[0] && !ty[1]) || cmdline_has("nofloppy"))
		return;
	buf = dma_alloc(36 * 512);
	if (buf && ((ULONG)(uintptr_t)buf ^ ((ULONG)(uintptr_t)buf + 36 * 512 - 1)) >> 16)
		buf = dma_alloc(36 * 512);      /* DMA can't cross 64 KB */
	if (!buf)
		return;
	pc_irq_handler[6] = fdc_irq;
	pc_irq_unmask(6);
	if (!reset()) {
		kprintf("floppy: no controller answers\n");
		pc_irq_handler[6] = NULL;
		outb(DOR, dor = 0x0C);
		return;
	}
	for (int u = 0; u < 2; u++) {
		struct drv *d = &drv[u];
		if (!ty[u] || ty[u] > 6)
			continue;
		d->type = ty[u];
		d->cyl = -1;
		d->changed = true;
		d->dev = (struct blkdev){ names[u], 2880, rd, wr, d };
		flop_register(u, &d->dev);
		kprintf("drive %c: floppy, %s\n", 'A' + u, what[ty[u]]);
	}
}
