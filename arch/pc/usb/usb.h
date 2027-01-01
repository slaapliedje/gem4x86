/* USB: keyboards, mice, sticks and hubs. usb.c finds the devices and reads their
 * reports; a driver for each kind of host controller moves the data. */
#ifndef PC_USB_H
#define PC_USB_H

#include <tos/types.h>
#include "../pci.h"

enum { USB_FULL, USB_LOW, USB_HIGH, USB_SUPER };

struct usbhc;

struct usbdev {
	struct usbhc *hc;
	struct usbdev *parent;              /* the hub it is on, NULL: the controller's own port */
	UBYTE port;                         /* there, from 1 */
	UBYTE speed, addr;
	UWORD mps0;                         /* the control pipe's packet size */
	UBYTE tt_addr, tt_port;             /* the high-speed hub that translates for it */
	UBYTE root_port, depth;
	ULONG route;                        /* xHCI: the ports on the way, 4 bits each */
	void *hcd;                          /* the driver's own */
	bool stays;                         /* a disk or a network card: others keep pointers to it, so it is never freed */
	bool gone;                          /* one of those, unplugged */
	volatile UWORD changed;             /* a hub: ports at which something happened, bit 1 for port 1 */
};

/* A pipe that brings reports: the driver keeps it going and calls done. */
struct usbin {
	struct usbdev *dev;
	UBYTE ep;                           /* endpoint number, without the direction bit */
	UWORD mps;
	UWORD size;                         /* bytes to ask for: mps, or more if reports are longer (UHCI brings mps at a time) */
	UBYTE interval;                     /* as in the descriptor */
	UBYTE *buf;                         /* 64 bytes (or size), reachable by the controller */
	void (*done)(struct usbin *x, int len);
	void *priv;
	UBYTE last[8];                      /* the keyboard's report before */
	/* A pad reports up to 1000 times a second, and we look 200 times: so many reports the controller fetches meanwhile (1 or
	 * USB_DEEP), one after the other. A Turtle Beach that has to wait too long starts again. deep: a page, reachable by the controller:
	 * USB_DEEP + 1 buffers of 64 bytes, and from DEEP_TD on room for the driver. buf is the one that has come, when done is called */
	UBYTE depth;
	UBYTE *deep;
	UBYTE bulk;                         /* a bulk pipe (a network card's), read as reports are; size up to 2 KB */
};

#define USB_DEEP 8
#define DEEP_TD  1024
static inline UBYTE *deep_buf(const struct usbin *x, int k) { return x->deep + 64 * k; }

/* One direction of a disk's pipes. The driver keeps its state in here. */
struct usbbulk {
	struct usbdev *dev;
	UBYTE ep;                           /* bit 7: in */
	UWORD mps;
	UBYTE toggle;
	int n;
	void *hcd;
};
#define USB_STALL (-2)

struct usbhc {
	const char *name;
	int ports;
	/* a device on a root port: connected? then reset it. The speed, or -1 */
	int (*port_reset)(struct usbhc *hc, int port);
	/* make the control pipe ready. A driver that gives addresses itself sets
	 * d->addr here; for the others it is 0 until usb.c has set it */
	int (*open)(struct usbdev *d);
	/* d->mps0 is known now */
	int (*mps_changed)(struct usbdev *d);
	/* a hub with so many ports (xHCI wants to know) */
	int (*is_hub)(struct usbdev *d, int ports, int think);
	/* a control transfer; the bytes moved, or negative */
	int (*control)(struct usbdev *d, const UBYTE setup[8], void *data, int len);
	int (*input)(struct usbin *x);
	/* For devices that come and go while the system runs; a driver without port_state and input_stop has none of that.
	 * port_state: bit 0 something is plugged in, bit 1 that has changed since the last time (and is cleared) */
	int (*port_state)(struct usbhc *hc, int port);
	void (*input_stop)(struct usbin *x);    /* no more reports: the pipe is free. Waits; not from an interrupt */
	void (*bulk_close)(struct usbbulk *p);  /* NULL: nothing to do, or close does it */
	void (*close)(struct usbdev *d);        /* the device is gone (NULL: nothing to do) */
	/* move up to 64 KB and wait: the bytes moved (fewer if a short packet
	 * ended it), USB_STALL, or -1. Not from an interrupt */
	int (*bulk_open)(struct usbbulk *p);
	int (*bulk)(struct usbbulk *p, void *data, int len, ULONG ms);
	void (*bulk_reset)(struct usbbulk *p);  /* after a stall: the toggle starts again */
	void (*poll)(struct usbhc *hc);     /* 200 times a second, in the timer interrupt */
	/* a bulk transfer out without waiting, from the timer interrupt too (a network card's frames): 1 started, 0 the
	 * last one is still going, -1 can't. NULL: none */
	int (*output)(struct usbbulk *p, const void *data, int len);
	/* one isochronous packet out, in the next frame, without waiting (a sound card's), from the timer interrupt: 1 started,
	 * 0 the last one is still going, -1 can't. NULL: none */
	int (*iso)(struct usbbulk *p, const void *data, int len);
	void *priv;
};

void usb_init(void);
void usb_poll(void);
void usb_work(void);                    /* was something plugged in or unplugged? From where a program may wait */
void *usb_page(void);                   /* 4 KB, zeroed, reachable by the controllers; NULL: no more */
void usb_page_free(void *p);
void usb_add(struct usbhc *hc);         /* drivers: a controller is ready */
void usb_wait(int ms);
bool trackpad_known(UWORD vendor, UWORD product);       /* trackpad.c */
int trackpad_start(struct usbdev *d);
void trackpad_in(struct usbin *x, int len);
void trackpad_mouse(struct usbin *x, int len);
bool gamepad_start(struct usbdev *d, int intf, int size, const UBYTE *dd);      /* gamepad.c: size of the report descriptor, or one of these: */
enum { PAD_360 = -1, PAD_GIP = -2 };    /* an Xbox 360's, one for the Xbox One and later */
void gamepad_greet(struct usbdev *d, const UBYTE *out);
void gamepad_gone(const struct usbdev *d);
const char *usb_joy_name(int n, ULONG *id);
struct joy;
bool usb_joy_n(int n, struct joy *j);
void gamepad_in(struct usbin *x, int len);
bool usb_joy(struct joy *j);            /* X_JOY: the one that was chosen, or the first (joy.c) */
bool usbnet_start(struct usbdev *d, const UBYTE *conf, int len, ULONG id);      /* usbnet.c: a network card? */
struct netcard;
struct netcard *usbnet_card(void);      /* the one found, or NULL */
void usbnet_gone(struct usbdev *d);     /* d was unplugged: if it was the card, it is quiet now (its link down) */
bool usbaudio_start(struct usbdev *d, const UBYTE *conf, int len, ULONG id);    /* usbaudio.c: a sound card? */
void usbaudio_frame(void);              /* every millisecond, from the platform's timer: the next packet */
void usbaudio_tell(void);
void usbaudio_gone(struct usbdev *d);   /* d was unplugged: if it was the card, the sound goes nowhere until one comes */
int usb_request(struct usbdev *d, UBYTE type, UBYTE req, UWORD value, UWORD index, void *data, int len);
void usb_storage(struct usbdev *d, int intf, const UBYTE *ep_in, const UBYTE *ep_out);
void usb_disks(void);                   /* storage.c: registers what was found */
void usb_platform(void);                /* gem4pi: its controllers, with usb_add (usb.c's usb_init) */

struct usbhc *uhci_probe(const struct pcidev *d);
struct usbhc *ohci_probe(const struct pcidev *d);
struct usbhc *ehci_probe(const struct pcidev *d);
struct usbhc *xhci_probe(const struct pcidev *d);
struct usbhc *xhci_mmio(volatile UBYTE *regs);  /* one whose registers are there already (gem4pi's Pi 5) */

/* Zeroed pages the controllers share with us, from the memory below 640 KB. */
void *dma_alloc(ULONG bytes);

/* A key as a PC keyboard's set 1 has it (arch/pc/pc.c); e0: the extended ones. */
void pc_key(UBYTE code, bool e0, bool released);

#ifdef __arm__
/* ARM (gem4pi): the controller's memory is normal memory, its registers device memory, and the two are not kept in
 * order with each other: what was written for it is out before a register says "go", and a register that says
 * "done" is read before what it wrote (as Linux's writel and readl). */
#define barrier() __asm__ volatile("dsb" : : : "memory")
static inline ULONG mmio_r(volatile UBYTE *b, ULONG r)
{
	ULONG v = *(volatile ULONG *)(volatile void *)(b + r);
	barrier();
	return v;
}
static inline void mmio_w(volatile UBYTE *b, ULONG r, ULONG v) { barrier(); *(volatile ULONG *)(volatile void *)(b + r) = v; }
#else
static inline ULONG mmio_r(volatile UBYTE *b, ULONG r) { return *(volatile ULONG *)(volatile void *)(b + r); }
static inline void mmio_w(volatile UBYTE *b, ULONG r, ULONG v) { *(volatile ULONG *)(volatile void *)(b + r) = v; }
#define barrier() __asm__ volatile("" : : : "memory")
#endif
static inline ULONG bus(const volatile void *p) { return (ULONG)(uintptr_t)p; }

#endif
