/* Random bytes, as from MiNT's /dev/urandom: a sponge over ChaCha20's rounds.
 * It takes in the processor's cycle counter at every interrupt (timer, keys,
 * mouse, disks) and network packet, and at the first use what the processor's
 * own generator gives, if it has one. After each output the part it came from
 * is wiped, so that later reading of the state tells nothing about it. */
#include <tos/arch.h>
#include <tos/kstring.h>
#include <tos/random.h>

ULONG arch_irq_save(void);
void arch_irq_restore(ULONG f);

static ULONG st[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 };
static int at;                          /* the next of words 0 to 7 to take something in */
static bool begun;

#define ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))
#define QR(a, b, c, d) (a += b, d = ROL(d ^ a, 16), c += d, b = ROL(b ^ c, 12), a += b, d = ROL(d ^ a, 8), c += d, b = ROL(b ^ c, 7))
#if defined(__clang__)
__attribute__((no_sanitize("undefined", "integer")))
#endif
static void mix(void)
{
	ULONG *s = st;
	for (int i = 0; i < 10; i++) {
		QR(s[0], s[4], s[8], s[12]);
		QR(s[1], s[5], s[9], s[13]);
		QR(s[2], s[6], s[10], s[14]);
		QR(s[3], s[7], s[11], s[15]);
		QR(s[0], s[5], s[10], s[15]);
		QR(s[1], s[6], s[11], s[12]);
		QR(s[2], s[7], s[8], s[13]);
		QR(s[3], s[4], s[9], s[14]);
	}
	at = 0;
}

void random_event(ULONG v)
{
	ULONG f = arch_irq_save();
	st[at++] ^= v;
	if (at == 8)
		mix();
	arch_irq_restore(f);
}

void random_bytes(void *p, ULONG n)
{
	UBYTE *d = p;
	if (!begun) {
		begun = true;
		for (int i = 0; i < 8; i++)
			random_event(arch_random(i));
	}
	while (n) {
		ULONG out[8], k = n > sizeof out ? sizeof out : n;
		ULONG f = arch_irq_save();
		st[at] ^= 0x80;                 /* what came in ends here */
		mix();
		memcpy(out, st, sizeof out);
		memset(st, 0, sizeof out);      /* gone, and can't be worked out backwards */
		mix();
		arch_irq_restore(f);
		memcpy(d, out, k);
		memset(out, 0, sizeof out);
		__asm__ volatile("" : : "r"(out) : "memory");
		d += k;
		n -= k;
	}
}
