/* The few libc routines a freestanding compiler may call on its own. */
#include <tos/types.h>

/* By the string instructions: TOS clears all of a program's memory, hundreds of
 * megabytes on some PCs, and scrolls its screen with these. */
void *memcpy(void *restrict d, const void *restrict s, size_t n)
{
	void *dp = d;
	const void *sp = s;
	size_t w = n >> 2;
	n &= 3;
	__asm__ volatile("rep movsl" : "+D"(dp), "+S"(sp), "+c"(w) : : "memory");
	__asm__ volatile("rep movsb" : "+D"(dp), "+S"(sp), "+c"(n) : : "memory");
	return d;
}

void *memmove(void *d, const void *s, size_t n)
{
	UBYTE *dp = d;
	const UBYTE *sp = s;
	if ((uintptr_t)d - (uintptr_t)s >= n || (dp < sp && sp - dp >= 4))      /* apart, or down by a word at least */
		return memcpy(d, s, n);
	if (dp < sp) {
		while (n--)
			*dp++ = *sp++;
	} else {
		if (dp - sp >= 4)
			for (; n >= 4; n -= 4) {
				ULONG v;
				__asm__ volatile("movl %1, %0" : "=r"(v) : "m"(sp[n - 4]) : "memory");
				__asm__ volatile("movl %1, %0" : "=m"(dp[n - 4]) : "r"(v) : "memory");
			}
		while (n--)
			dp[n] = sp[n];
	}
	return d;
}

void *memset(void *d, int c, size_t n)
{
	void *dp = d;
	size_t w = n >> 2;
	n &= 3;
	__asm__ volatile("rep stosl" : "+D"(dp), "+c"(w) : "a"((UBYTE)c * 0x01010101u) : "memory");
	__asm__ volatile("rep stosb" : "+D"(dp), "+c"(n) : "a"(c) : "memory");
	return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const UBYTE *ap = a, *bp = b;
	for (; n; n--, ap++, bp++)
		if (*ap != *bp)
			return *ap - *bp;
	return 0;
}

int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return (UBYTE)*a - (UBYTE)*b;
}

size_t strlen(const char *s)
{
	const char *p = s;
	while (*p)
		p++;
	return (size_t)(p - s);
}
