/* System variables the AES reads at fixed addresses on the 68000, the OS header, and starting the AES. */
#include <tos/bios.h>
#include <tos/gemdos.h>
#include <tos/kprintf.h>
#include <tos/aes.h>


UWORD x86_bootdev(void);
UBYTE *x86_conterm(void);
LONG *x86_cookie_jar(void);

UWORD x86_bootdev(void) { return sv.bootdev; }
UBYTE *x86_conterm(void) { return &sv.conterm; }
LONG *x86_cookie_jar(void) { return (LONG *)(void *)sv.p_cookies; }

/* The OS header, laid out as the longs the AES and desktop read from it
 * (*(LONG **)0x4F2, then [2] for the ROM header): [0] has os_version in its
 * low word, [2] points to the header itself, [7] has os_conf (country << 1,
 * 0 USA) in its high word. TOS 5.01 is what the AES is. */
extern void *run;                       /* GEMDOS */
LONG x86_oshdr68[12] = {
	[0] = 0x602E0501L,
	[2] = (LONG)(uintptr_t)x86_oshdr68,
	[7] = 0x00000000L,
	[10] = (LONG)(uintptr_t)&run,   /* os_run: the current process's basepage */
};

#ifdef FREE
LONG aes_boot(void) { return -33; }     /* only XGEM (boot word "xgem") */
#else
extern void aes_entry(void);            /* aes/switch.S */

/* The AES returns only if it fails to start. */
LONG aes_boot(void)
{
	LONG bp = Pexec(5, NULL, "", NULL);     /* a basepage, no program */
	if (bp <= 0)
		return bp;
	((void **)(uintptr_t)bp)[2] = (void *)aes_entry;        /* p_tbase */
	return Pexec(4, NULL, (const char *)(uintptr_t)bp, NULL);
}
#endif
