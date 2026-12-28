/* The remote link: tools/remote.py on another machine looks at this PC, works
 * its keyboard and mouse, moves files and starts it again. For finding out
 * what a real PC has, and for trying new kernels on it.
 *
 * It can do anything here. So it is only there with the boot word
 * remote=KEY (32 hex digits), and every packet both ways carries a SipHash
 * of its content under that key; an answer also depends on a number of ours,
 * drawn at every start, and what changes something is done once, in order:
 * a recorded packet is no use. The content itself is not secret.
 *
 *   to us:   "TOSr" seq op a b c   data ...  mac (8 bytes)
 *   from us: "TOSR" seq result n   data ...  mac
 *
 * Packets are handled in the timer interrupt, also when a program hangs. Files
 * are GEMDOS's business: those commands wait for the running program to call
 * the system, and are done then (remote_work). */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/fb.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "../usb/usb.h"
#include "net.h"

enum { R_HELLO, R_PEEK, R_POKE, R_IN, R_OUT, R_PCIR, R_PCIW, R_LOG, R_KEY, R_MOUSE, R_SCREEN, R_REBOOT, R_CPUID,
       R_STAGE, R_UNSTAGE, R_FILE, R_STATE, R_PALETTE, R_SNAP };
#define DATA 1024                       /* at most in a packet */
#define STAGE 32768u

struct packet { char magic[4]; ULONG seq, op, a, b, c; UBYTE data[DATA + 8]; };

static uint64_t key[2], nonce;
static bool open_;
#define SNAP_MEMORY 0x180000u
extern void *snap_memory;               /* arch/pc/pc.c */
static ULONG stage_seq;
static uint64_t stage_seen;             /* the 64 numbers up to stage_seq: which came */
static ULONG last, last_result;         /* of the commands that change something */
static UBYTE stage[STAGE] __attribute__((aligned(8)));
static struct { ULONG kind, at, n; char name[128]; } job;
static volatile bool job_waits;
static volatile LONG job_result;
static volatile ULONG works;            /* how often the system was called */

bool gd_ready(void);                    /* gemdos/proc.c: may GEMDOS be called here? */
LONG gd_nested(LONG *a);
extern UBYTE log_ring[];                /* pc.c */
extern volatile ULONG log_count;
#define LOG_SIZE 32768u
bool mmu_there(ULONG a);                /* mmu.c */
void pc_cpuid(ULONG leaf, ULONG sub, ULONG *r);         /* cpu.c */

/* ---- SipHash-2-4 ------------------------------------------------------------------------ */

static inline uint64_t rol(uint64_t v, int n) { return v << n | v >> (64 - n); }
static uint64_t sip(const UBYTE *p, int len, uint64_t extra)
{
	uint64_t v0 = key[0] ^ 0x736f6d6570736575ull, v1 = key[1] ^ 0x646f72616e646f6dull;
	uint64_t v2 = key[0] ^ 0x6c7967656e657261ull, v3 = key[1] ^ 0x7465646279746573ull;
#define ROUND v0 += v1; v1 = rol(v1, 13); v1 ^= v0; v0 = rol(v0, 32); v2 += v3; v3 = rol(v3, 16); v3 ^= v2; \
	v0 += v3; v3 = rol(v3, 21); v3 ^= v0; v2 += v1; v1 = rol(v1, 17); v1 ^= v2; v2 = rol(v2, 32);
#define EAT(m) { uint64_t m_ = (m); v3 ^= m_; ROUND ROUND v0 ^= m_; }
	EAT(extra)
	int n = len + 8;
	for (; len >= 8; len -= 8, p += 8) {
		uint64_t m;
		memcpy(&m, p, 8);
		EAT(m)
	}
	uint64_t t = (uint64_t)(ULONG)n << 56;
	for (int i = 0; i < len; i++)
		t |= (uint64_t)p[i] << (8 * i);
	EAT(t)
	v2 ^= 0xFF;
	ROUND ROUND ROUND ROUND
	return v0 ^ v1 ^ v2 ^ v3;
}

bool remote_start(const char *k);
bool remote_start(const char *k)
{
	key[0] = key[1] = 0;
	for (int i = 0; i < 32; i++) {
		int c = k[i], v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
		if (v < 0)
			return false;
		((UBYTE *)key)[i / 2] = (UBYTE)(((UBYTE *)key)[i / 2] << 4 | v);
	}
	open_ = true;
	return true;
}

static void draw(void)                  /* the number for this start: from everything that differs */
{
	static ULONG n;
	ULONG x[6] = { arch_gettime(), sv.hz_200, ++n, 0, 0, 0 };
	for (int i = 0; i < 64; i++) {          /* the timer chip's count, read unevenly */
		outb(0x43, 0);
		ULONG v = inb(0x40);
		v |= (ULONG)inb(0x40) << 8;
		x[3 + i % 3] = x[3 + i % 3] * 31 + v;
	}
	nonce = sip((const UBYTE *)x, sizeof x, 0x4E4F4E43u);
	if (!nonce)
		nonce = 1;
}

/* ---- commands ------------------------------------------------------------------------------ */

static struct { char magic[4]; ULONG seq, result, n; UBYTE data[DATA + 8]; } reply;

static void answer(ULONG seq, ULONG result, ULONG n)
{
	memcpy(reply.magic, "TOSR", 4);
	reply.seq = seq;
	reply.result = result;
	reply.n = n;
	uint64_t m = sip((const UBYTE *)&reply, (int)(16 + n), nonce ^ 0x55);
	memcpy(reply.data + n, &m, 8);
	net_reply(&reply, (int)(24 + n));
}

static bool can(ULONG a, ULONG n) { return n && a + n > a && mmu_there(a) && mmu_there(a + n - 1); }

static ULONG in_(ULONG p, ULONG w) { return w == 1 ? inb((UWORD)p) : w == 2 ? inw((UWORD)p) : inl((UWORD)p); }

static bool change(const struct packet *p, ULONG n, ULONG *r)   /* false: not one of these */
{
	*r = 0;
	switch (p->op) {
	case R_POKE:                            /* at a, items of b bytes */
		if (!can(p->a, n) || p->b - 1 > 3 || p->a % p->b)
			*r = 1;
		else
			for (ULONG i = 0; i + p->b <= n; i += p->b) {
				if (p->b == 1) *(volatile UBYTE *)(uintptr_t)(p->a + i) = p->data[i];
				else if (p->b == 2) *(volatile UWORD *)(uintptr_t)(p->a + i) = *(const UWORD *)(const void *)(p->data + i);
				else if (p->b == 4) *(volatile ULONG *)(uintptr_t)(p->a + i) = *(const ULONG *)(const void *)(p->data + i);
				else break;
			}
		return true;
	case R_OUT:
		if (p->b == 1) outb((UWORD)p->a, (UBYTE)p->c);
		else if (p->b == 2) outw((UWORD)p->a, (UWORD)p->c);
		else outl((UWORD)p->a, p->c);
		return true;
	case R_PCIW: {
		struct pcidev d = { .bus = (UBYTE)(p->a >> 8), .dev = p->a >> 3 & 31, .fn = p->a & 7 };
		pci_write32(&d, (int)(p->b & 0xFC), p->c);
		return true;
	}
	case R_KEY:
		if (!p->b && (p->a & 0x7F) >= 0x59 && (p->a & 0x7F) <= 0x5D) {    /* the wheel (kernel/kbd.c) */
			extern void bios_wheel(int right, int down);
			if (!p->c && !(p->a & 0x80))
				bios_wheel(p->a == 0x5C ? -1 : p->a == 0x5D, p->a == 0x59 ? -1 : p->a == 0x5A);
			return true;
		}
		pc_key((UBYTE)p->a, p->b & 1, p->b & 2); return true;
	case R_MOUSE: bios_mouse((int)p->a, (int)p->b, (int)p->c); return true;
	case R_STAGE:
		if (p->a > STAGE || n > STAGE - p->a) *r = 1;
		else memcpy(stage + p->a, p->data, n);
		return true;
	case R_FILE:                            /* what, handle or mode, length; the name is the data */
		if (job_waits) {
			*r = 2;
			return true;
		}
		job.kind = p->a;
		job.at = p->b;
		job.n = p->c > STAGE ? STAGE : p->c;
		memset(job.name, 0, sizeof job.name);
		memcpy(job.name, p->data, n < sizeof job.name - 1 ? n : sizeof job.name - 1);
		fence();
		job_waits = true;
		return true;
	case R_REBOOT: *r = job_waits ? 2 : 0; return true;
	}
	return false;
}

void remote_packet(UBYTE *q, int len)
{
	static struct packet p __attribute__((aligned(8)));
	if (!open_ || len < 32 || len > (int)sizeof p || memcmp(q, "TOSr", 4))
		return;
	memcpy(&p, q, (size_t)len);
	ULONG n = (ULONG)len - 32, r = 0;
	uint64_t m;
	memcpy(&m, (const UBYTE *)&p + len - 8, 8);
	if (p.op == R_HELLO) {
		if (m != sip((const UBYTE *)&p, len - 8, 0))
			return;
		/* the other side starts: a number of ours for it, in the clear, under the key */
		draw();
		last = stage_seq = 0;
		stage_seen = 0;
		const char *v = "gem4x86 " TOSX_VERSION " (" __DATE__ " " __TIME__ ")";
		memcpy(reply.magic, "TOSH", 4);
		reply.seq = p.seq;
		reply.result = net_ip;
		reply.n = 8 + 40;
		memset(reply.data, 0, 48);
		memcpy(reply.data, &nonce, 8);
		for (int i = 0; i < 39 && v[i]; i++)
			reply.data[8 + i] = (UBYTE)v[i];
		m = sip((const UBYTE *)&reply, 16 + 48, (uint64_t)p.a << 32 | p.b);
		memcpy(reply.data + 48, &m, 8);
		net_reply(&reply, 24 + 48);
		return;
	}
	if (!nonce || m != sip((const UBYTE *)&p, len - 8, nonce))
		return;
	if (p.op == R_POKE || p.op == R_OUT || p.op == R_PCIW || p.op == R_KEY || p.op == R_MOUSE ||
	    p.op == R_FILE || p.op == R_REBOOT) {
		if (p.seq == last) {                    /* our answer was lost */
			answer(p.seq, last_result, 0);
			return;
		}
		if (p.seq < last)
			return;
		last = p.seq;
		(void)change(&p, n, &r);
		last_result = r;
		answer(p.seq, r, 0);
		if (p.op == R_REBOOT && !r) {
			net_us(20000);
			arch_reboot(true);
		}
		return;
	}
	ULONG c = p.c > DATA ? DATA : p.c;
	switch (p.op) {
	case R_PEEK:                                    /* a, items of b bytes, c bytes */
		if (p.b - 1 > 3 || p.a % p.b) {
			answer(p.seq, 1, 0);
			return;
		}
		if (!can(p.a, c)) {
			if (!c || !mmu_map_io(p.a, c)) {
				answer(p.seq, 1, 0);
				return;
			}
		}
		for (ULONG i = 0; i + p.b <= c && p.b; i += p.b) {
			if (p.b == 1) reply.data[i] = *(volatile UBYTE *)(uintptr_t)(p.a + i);
			else if (p.b == 2) *(UWORD *)(void *)(reply.data + i) = *(volatile UWORD *)(uintptr_t)(p.a + i);
			else if (p.b == 4) *(ULONG *)(void *)(reply.data + i) = *(volatile ULONG *)(uintptr_t)(p.a + i);
			else break;
		}
		answer(p.seq, 0, c);
		return;
	case R_IN: answer(p.seq, in_(p.a, p.b), 0); return;
	case R_PCIR: {
		struct pcidev d = { .bus = (UBYTE)(p.a >> 8), .dev = p.a >> 3 & 31, .fn = p.a & 7 };
		for (int i = 0; i < 256; i += 4)
			*(ULONG *)(void *)(reply.data + i) = pci_read32(&d, i);
		answer(p.seq, 0, 256);
		return;
	}
	case R_LOG: {                                   /* from byte a on; the result is how many there are */
		ULONG from = p.a, k = 0, end = log_count;
		if (end - from > LOG_SIZE) from = end > LOG_SIZE ? end - LOG_SIZE : 0;
		for (; k < DATA && from + k < end; k++)
			reply.data[k] = log_ring[(from + k) % LOG_SIZE];
		answer(p.seq, from + k, k);
		return;
	}
	case R_SCREEN: {
		ULONG s[6] = { (ULONG)(uintptr_t)fb.base, (ULONG)fb.width, (ULONG)fb.height, (ULONG)fb.pitch, (ULONG)fb.bpp, sv.hz_200 };
		memcpy(reply.data, s, sizeof s);
		answer(p.seq, fb.base != NULL, sizeof s);
		return;
	}
	case R_SNAP: {                                  /* c rows of so many bytes (c: rows << 16 | bytes), b apart, copied in one go; where to */
		ULONG rows = p.c >> 16, n4 = (p.c & 0xFFFF) / 4, at = p.a, k = 0;
		if (!snap_memory || rows * n4 * 4 > SNAP_MEMORY || !can(p.a, p.b * rows)) {
			answer(p.seq, 0, 0);
			return;
		}
		for (ULONG y = 0; y < rows; y++, at += p.b)
			for (ULONG x = 0; x < n4; x++)
				((ULONG *)snap_memory)[k++] = ((const volatile ULONG *)(uintptr_t)at)[x];
		answer(p.seq, (ULONG)(uintptr_t)snap_memory, 0);
		return;
	}
	case R_PALETTE:
		if (fb.base && fb.bpp == 8)
			fb_rgb_regs(false, 0, 256, (ULONG *)(void *)reply.data);
		answer(p.seq, 0, 1024);
		return;
	case R_CPUID: pc_cpuid(p.a, p.b, (ULONG *)(void *)reply.data); answer(p.seq, 0, 16); return;
	case R_STAGE:                           /* several are on their way at once, in any order: each is done once */
		if (p.seq > stage_seq) {
			stage_seen = p.seq - stage_seq < 64 ? stage_seen << (p.seq - stage_seq) : 0;
			stage_seq = p.seq;
		} else if (stage_seq - p.seq >= 64)
			return;
		if (p.seq > last && !(stage_seen >> (stage_seq - p.seq) & 1)) {
			stage_seen |= 1ull << (stage_seq - p.seq);
			(void)change(&p, n, &r);
			answer(p.seq, r, 0);
		} else if (stage_seen >> (stage_seq - p.seq) & 1)       /* our answer was lost */
			answer(p.seq, 0, 0);
		return;
	case R_UNSTAGE:
		if (p.a > STAGE || c > STAGE - p.a) c = 0;
		memcpy(reply.data, stage + p.a, c);
		answer(p.seq, 0, c);
		return;
	case R_STATE: {
		LONG s[4] = { job_waits, job_result, (LONG)works, (LONG)sv.hz_200 };
		memcpy(reply.data, s, sizeof s);
		answer(p.seq, 0, sizeof s);
		return;
	}
	}
	answer(p.seq, 0xFFFFFFFFu, 0);
}

/* ---- files, when the running program calls the system (arch/pc/cpu.c) ------------------------------ */

#define CALL(...) gd_nested((LONG[8]){ __VA_ARGS__ })
#define P(p) ((LONG)(uintptr_t)(p))

static LONG list(const char *mask)      /* a directory, as text in the stage */
{
	static UBYTE dta[44];
	static const char hex[] = "0123456789abcdef";
	ULONG n = 0;
	LONG old = CALL(0x2F), r;
	(void)CALL(0x1A, P(dta));
	for (r = CALL(0x4E, P(mask), 0x37); r == 0 && n < STAGE - 80; r = CALL(0x4F)) {
		ULONG size;
		memcpy(&size, dta + 26, 4);
		stage[n++] = (UBYTE)hex[dta[21] >> 4];
		stage[n++] = (UBYTE)hex[dta[21] & 15];
		stage[n++] = ' ';
		for (int i = 28; i >= 0; i -= 4)
			stage[n++] = (UBYTE)hex[size >> i & 15];
		stage[n++] = ' ';
		for (int i = 0; i < 13 && dta[30 + i]; i++)
			stage[n++] = dta[30 + i];
		stage[n++] = '\n';
	}
	(void)CALL(0x1A, old);
	return n || r == -49 || r == -33 ? (LONG)n : r;
}

/* Every command opens and closes its file itself: the program that happens
 * to run may be another one the next time. */
static LONG piece(bool write)
{
	LONG h = write && !job.at ? CALL(0x3C, P(job.name), 0) : CALL(0x3D, P(job.name), write ? 1 : 0), r;
	if (h < 0)
		return h;
	r = job.at ? CALL(0x42, (LONG)job.at, h, 0) : 0;
	if (r >= 0)
		r = CALL(write ? 0x40 : 0x3F, h, (LONG)job.n, P(stage));
	LONG c = CALL(0x3E, h);
	return r < 0 ? r : c < 0 ? c : r;
}

void remote_work(void);
void remote_work(void)
{
	static bool inside;
	if (!open_ || inside || !gd_ready())
		return;
	works++;
	if (!job_waits)
		return;
	inside = true;
	LONG r = -32;
	job.name[63] = job.name[127] = 0;
	switch (job.kind) {
	case 0: r = piece(false); break;
	case 1: r = piece(true); break;
	case 2: r = list(job.name); break;
	case 3: r = CALL(0x41, P(job.name)); break;                             /* Fdelete */
	case 4: r = CALL(0x56, 0, P(job.name), P(job.name + 64)); break;        /* Frename */
	case 5: r = CALL(0x39, P(job.name)); break;                             /* Dcreate */
	}
	job_result = r;
	fence();
	job_waits = false;
	inside = false;
}
