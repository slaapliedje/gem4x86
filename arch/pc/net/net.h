/* Network cards and a small IP: enough for the remote link (remote.c).
 * Everything runs in the timer interrupt, polled; no card interrupt is used. */
#ifndef PC_NET_H
#define PC_NET_H

#include <tos/types.h>
#include "../pci.h"
#if defined(__i386__) || defined(__x86_64__)
#include "../io.h"
#endif

struct netcard {
	const char *name;
	UBYTE mac[6];
	bool (*send)(const void *frame, int len);       /* false: no room now */
	int (*recv)(void *frame, int max);              /* a frame without its checksum; 0: none */
	bool (*link)(void);                             /* NULL: can't tell */
	int room;                                       /* whole frames it can hold; 0: 28 or more */
	void (*tell)(void);                             /* its state on the screen, for net_watch; may be NULL */
	int (*speed)(void);                             /* megabits, NET_FULL: both ways at once; 0: can't tell; may be NULL */
};

#define NET_FULL 0x10000
#define NF 1536                         /* a frame's buffer */

struct netcard *e1000_probe(const struct pcidev *d);
struct netcard *e100_probe(const struct pcidev *d);
struct netcard *rtl8139_probe(const struct pcidev *d);
struct netcard *rtl8169_probe(const struct pcidev *d);
struct netcard *nforce_probe(const struct pcidev *d);
struct netcard *pcnet_probe(const struct pcidev *d);
struct netcard *tulip_probe(const struct pcidev *d);
struct netcard *el3_probe(const struct pcidev *d);
struct netcard *el3_isa(void);
struct netcard *ne2k_probe(const struct pcidev *d);     /* NULL: on the ISA bus */

void net_init(void);
void inet_start(void);                  /* inet.c: connections for programs */
void inet_address(ULONG ip, ULONG mask, ULONG gate);
void inet_frame(const UBYTE *f, int len);
void inet_tick(void);
struct netserv;
void clock_get(struct netserv *s);      /* clock.c: the clock from a time server */
void clock_put(const struct netserv *s);
void clock_now(void);
void clock_tick(void);                  /* with inet_tick */
void clock_work(void);                  /* outside of interrupts: the clock is set */
void net_poll(void);                    /* 200 Hz */
void net_watch(void);                   /* how the network is doing, on the screen */
/* UDP, from inside net_poll: an answer to the packet being handled */
void net_reply(const void *data, int len);
void remote_packet(UBYTE *data, int len);       /* what came for port REMOTE_PORT */
extern struct netcard *net_card;
extern ULONG net_ip;
#define REMOTE_PORT 4068

#define NET_MEMORY 0x110000u            /* pc.c sets it aside for inet.c, with the boot words for a network */
extern void *net_memory;
void *dma_alloc(ULONG bytes);           /* arch/pc/pc.c */
void net_wait(ULONG ticks);             /* 5 ms each */
#if defined(__i386__) || defined(__x86_64__)
static inline void net_us(int us) { while (us-- > 0) (void)inb(0x61); }
#else
void net_us(int us);                    /* gem4pi: its own */
struct netcard *arch_netcard(void);     /* gem4pi: a card of the machine's own (the Pi 4's GENET), or NULL */
#endif

static inline UWORD swap16(UWORD v) { return (UWORD)(v << 8 | v >> 8); }
static inline ULONG swap32(ULONG v) { return v << 24 | (v & 0xFF00) << 8 | (v >> 8 & 0xFF00) | v >> 24; }
static inline ULONG nr(volatile UBYTE *b, ULONG r) { return *(volatile ULONG *)(volatile void *)(b + r); }
static inline void nw(volatile UBYTE *b, ULONG r, ULONG v) { *(volatile ULONG *)(volatile void *)(b + r) = v; }
#define fence() __asm__ volatile("" : : : "memory")

#endif
