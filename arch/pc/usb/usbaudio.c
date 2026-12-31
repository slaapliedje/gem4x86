/* USB sound cards (USB Audio Class 1), for kernel/sound.c: the class every USB speaker, headset and sound stick
 * has. Frames go out as they are, 16-bit stereo at 48 kHz, one packet a millisecond on an isochronous pipe
 * (usbhc.iso); the platform calls usbaudio_frame() each millisecond to send it. The ring kernel/sound.c writes
 * ahead in is ours, in plain memory; pos is the frame the next packet starts with. One card: the first one found.
 * Unplugged, the ring goes on at the same pace into nothing, so that the mixer and programs waiting for their
 * samples to end go on; one plugged in again plays it.
 * The streaming interface (class 1, 2) has the pipe in a setting other than 0, with a Type I format descriptor
 * saying how many channels, how many bytes each and which rates. */
#include <tos/arch.h>
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/sound.h>
#include "usb.h"

#define RATE    48000
#define PER_MS  (RATE / 1000)           /* frames in a packet */
#define RING    4096                    /* frames: kernel/sound.c's 40 ms ahead and 256 behind fit */
static struct usbdev *dev;
static struct usbbulk out;
static WORD ring[2 * RING];
static volatile ULONG at;               /* the next frame to go */
static ULONG sent, missed;
static bool started;                    /* kernel/sound.c has the card */

static ULONG pos(void) { return at; }

static void put(ULONG from, const WORD *lr, ULONG n)
{
	if (lr)
		memcpy(ring + 2 * from, lr, 4 * n);
	else
		memset(ring + 2 * from, 0, 4 * n);
}

static const struct sndcard card = { "USB", RATE, RING, pos, put, NULL };

void usbaudio_frame(void)
{
	WORD pk[2 * PER_MS];
	if (!started)
		return;
	if (!dev) {                             /* none now: as if it played */
		at = (at + PER_MS) & (RING - 1);
		return;
	}
	ULONG a = at, k = RING - a;
	if (k >= PER_MS)
		memcpy(pk, ring + 2 * a, sizeof pk);
	else {
		memcpy(pk, ring + 2 * a, 4 * k);
		memcpy(pk + 2 * k, ring, 4 * (PER_MS - k));
	}
	int r = dev->hc->iso(&out, pk, sizeof pk);
	if (r > 0) {
		at = (a + PER_MS) & (RING - 1);
		sent++;
	} else
		missed++;
}

static ULONG rate(const UBYTE *p) { return (ULONG)p[0] | (ULONG)p[1] << 8 | (ULONG)p[2] << 16; }

struct uac { int intf, alt, cs_ep; bool other_rates; const UBYTE *ep; };

/* A setting of a streaming interface that takes 2 channels of 16 bits at 48 kHz, on an isochronous pipe out. */
static bool find(const UBYTE *c, int len, struct uac *u)
{
	int intf = -1, alt = 0, cls = 0, sub = 0;
	bool fmt = false, rates = false;
	const UBYTE *ep = NULL;
	for (int i = 0; i + 1 < len && c[i] >= 2 && i + c[i] <= len; i += c[i]) {
		const UBYTE *p = c + i;
		if (p[1] == 4 && p[0] >= 9) {           /* an interface: the setting before it, if it was one */
			if (fmt && ep)
				break;
			intf = p[2];
			alt = p[3];
			cls = p[5];
			sub = p[6];
			fmt = rates = false;
			ep = NULL;
		} else if (cls != 1 || sub != 2 || alt == 0)
			;
		else if (p[1] == 0x24 && p[2] == 2 && p[0] >= 8 && p[3] == 1 && p[4] == 2 && p[5] == 2 && p[6] == 16) {
			/* Type I, stereo, 2 bytes, 16 bits: which rates (0: a range from..to, else a list) */
			int n = p[7];
			if (n == 0 && p[0] >= 14) {
				fmt = rate(p + 8) <= RATE && RATE <= rate(p + 11);
				rates = true;
			} else
				for (int k = 0; k < n && 8 + 3 * k + 2 < p[0]; k++)
					fmt |= rate(p + 8 + 3 * k) == RATE;
			if (n > 1)
				rates = true;
		} else if (p[1] == 5 && p[0] >= 7 && !(p[2] & 0x80) && (p[3] & 3) == 1 && (p[4] | p[5] << 8) >= 4 * PER_MS)
			ep = p;
	}
	if (!fmt || !ep)
		return false;
	*u = (struct uac){ .intf = intf, .alt = alt, .other_rates = rates, .ep = ep };
	return true;
}

bool usbaudio_start(struct usbdev *d, const UBYTE *c, int len, ULONG id)
{
	struct uac u;
	if (dev || !d->hc->iso || !find(c, len, &u))
		return false;
	if (usb_request(d, 1, 11, (UWORD)u.alt, (UWORD)u.intf, NULL, 0) < 0) {      /* SET_INTERFACE */
		kprintf("usbaudio: %04lx:%04lx won't take setting %d\n", id >> 16, id & 0xFFFF, u.alt);
		return false;
	}
	if (u.other_rates) {                    /* SET_CUR sampling frequency, to the endpoint */
		UBYTE f[3] = { RATE & 0xFF, RATE >> 8 & 0xFF, RATE >> 16 };
		(void)usb_request(d, 0x22, 1, 0x0100, u.ep[2], f, 3);
	}
	out = (struct usbbulk){ .dev = d, .ep = u.ep[2], .mps = (UWORD)(u.ep[4] | u.ep[5] << 8) };
	if (!started)
		memset(ring, 0, sizeof ring);
	kprintf("usbaudio: %04lx:%04lx, interface %d setting %d, endpoint %d\n", id >> 16, id & 0xFFFF, u.intf, u.alt,
	        u.ep[2] & 15);
	dev = d;
	if (!started)
		snd_start(&card);
	started = true;
	return true;
}

void usbaudio_gone(struct usbdev *d)    /* from usb.c's drop, before d is freed */
{
	if (d != dev)
		return;
	ULONG f = arch_irq_save();              /* usbaudio_frame, in the timer interrupt, sends no more to it */
	dev = NULL;
	arch_irq_restore(f);
	kprintf("usbaudio: unplugged\n");
}

void usbaudio_tell(void) { kprintf("usbaudio: %lu packets sent, %lu missed\n", sent, missed); }
