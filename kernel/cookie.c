/* The cookie jar. The last entry has id 0 and the jar's size in slots as its
 * value. */
#include <tos/bios.h>
#include <tos/cookie.h>

#define SLOTS 32
static struct cookie jar[SLOTS];

void cookie_init(void)
{
	jar[0] = (struct cookie){ 0, SLOTS };
	sv.p_cookies = jar;
}

bool cookie_add(LONG id, LONG value)
{
	struct cookie *c = sv.p_cookies;
	int i = 0;
	for (; c[i].id; i++) {
		if (c[i].id == id) {
			c[i].value = value;
			return true;
		}
	}
	LONG size = c[i].value;
	if (i + 1 >= size)
		return false;
	c[i + 1] = c[i];                    /* move the end marker */
	c[i] = (struct cookie){ id, value };
	return true;
}

bool cookie_get(LONG id, LONG *value)
{
	for (const struct cookie *c = sv.p_cookies; c && c->id; c++) {
		if (c->id == id) {
			if (value)
				*value = c->value;
			return true;
		}
	}
	return false;
}

/* Ssystem (GEMDOS 0x154, FreeMiNT), for mintlib: it asks Ssystem(-1) at
 * startup and then reads cookies and system variables through it, where on
 * plain TOS it would peek at low memory in supervisor mode. Here the system
 * variables are a struct in the kernel (tos/bios.h), so S_GETLVAL, S_GETWVAL
 * and S_GETBVAL map their documented 68000 addresses onto it. */
#define S_OSNAME     0
#define S_OSXNAME    1
#define S_OSVERSION  2
#define S_OSFEATURES 7
#define S_GETCOOKIE  8
#define S_GETLVAL   10
#define S_GETWVAL   11
#define S_GETBVAL   12

extern LONG x86_oshdr68[];              /* aesboot.c: the OS header */
extern int arch_paging(void);

static bool sysvar(ULONG addr, ULONG size, LONG *v)
{
	switch (size << 16 | addr) {
	case 4u << 16 | 0x4BA: *v = (LONG)sv.hz_200; return true;
	case 4u << 16 | 0x466: *v = (LONG)sv.frclock; return true;
	case 4u << 16 | 0x42E: *v = (LONG)sv.phystop; return true;
	case 4u << 16 | 0x432: *v = (LONG)sv.membot; return true;
	case 4u << 16 | 0x436: *v = (LONG)sv.memtop; return true;
	case 4u << 16 | 0x4C2: *v = (LONG)sv.drvbits; return true;
	case 4u << 16 | 0x4F2: *v = (LONG)(uintptr_t)x86_oshdr68; return true;
	case 4u << 16 | 0x5A0: *v = (LONG)(uintptr_t)sv.p_cookies; return true;
	case 2u << 16 | 0x442: *v = sv.timr_ms; return true;
	case 2u << 16 | 0x446: *v = sv.bootdev; return true;
	case 2u << 16 | 0x4A6: *v = sv.nflops; return true;
	case 2u << 16 | 0x452: *v = sv.vblsem; return true;
	case 1u << 16 | 0x484: *v = sv.conterm; return true;
	default: return false;
	}
}

LONG k_ssystem(WORD mode, ULONG arg1, ULONG arg2)
{
	LONG v = 0;
	switch (mode) {
	case -1:
		return 0;                       /* Ssystem is here */
	case S_OSNAME:
		return COOKIE('M', 'i', 'N', 'T');
	case S_OSXNAME:
		return COOKIE('x', '8', '6', ' ');
	case S_OSVERSION:
		return cookie_get(COOKIE('M', 'i', 'N', 'T'), &v) ? v : 0;
	case S_OSFEATURES:
		return arch_paging() ? 1 : 0;   /* bit 0: memory protection */
	case S_GETCOOKIE:
		if (!cookie_get((LONG)arg1, &v))
			return -1;              /* EERROR: no such cookie */
		if (!arg2)
			return v;
		*(LONG *)(uintptr_t)arg2 = v;
		return 0;
	case S_GETLVAL:
	case S_GETWVAL:
	case S_GETBVAL:
		if (!sysvar(arg1, mode == S_GETLVAL ? 4u : mode == S_GETWVAL ? 2u : 1u, &v))
			return -36;             /* EACCES */
		return v;
	default:
		return -32;                     /* EINVFN: not here */
	}
}
