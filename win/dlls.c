/* Windows's own DLLs, as far as they are there */
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "win.h"

#define T(n) extern struct fn n##_fns[]
T(kernel32); T(user32); T(gdi32); T(advapi32); T(winmm); T(ole32); T(shell32); T(comctl32); T(comdlg32); T(dsetup); T(version); T(more); T(ntdll); T(ntoskrnl); T(service); T(thread); T(wave); T(imm32); T(oleaut32); T(winspool); T(ddraw); T(dsound); T(dinput); T(wsock32);
extern const int wsock32_n;
T(quartz); T(dplayx); T(music);
extern const int kernel32_n, user32_n, gdi32_n, advapi32_n, others_n[5], version_n, more_n, ntdll_n, ntoskrnl_n, service_n, thread_n, wave_n, music_n;

struct dll dlls[] = {
	{ "KERNEL32.DLL", kernel32_fns, 0, 0 }, { "USER32.DLL", user32_fns, 0, 0 }, { "GDI32.DLL", gdi32_fns, 0, 0 }, { "ADVAPI32.DLL", advapi32_fns, 0, 0 },
	{ "WINMM.DLL", winmm_fns, 0, 0 }, { "OLE32.DLL", ole32_fns, 0, 0 }, { "SHELL32.DLL", shell32_fns, 0, 0 }, { "COMCTL32.DLL", comctl32_fns, 0, 0 }, { "COMDLG32.DLL", comdlg32_fns, 0, 0 }, { "DSETUP.DLL", dsetup_fns, 3, 0 }, { "VERSION.DLL", version_fns, 0, 0 }, { "NTDLL.DLL", ntdll_fns, 0, 0 }, { "NTOSKRNL.EXE", ntoskrnl_fns, 0, 0 }, { "IMM32.DLL", imm32_fns, 4, 0 }, { "OLEAUT32.DLL", oleaut32_fns, 2, 0 }, { "WINSPOOL.DRV", winspool_fns, 1, 0 }, { "DDRAW.DLL", ddraw_fns, 3, 0 }, { "DSOUND.DLL", dsound_fns, 4, 0 }, { "DINPUT.DLL", dinput_fns, 1, 0 }, { "WSOCK32.DLL", wsock32_fns, 0, 0 },
	/* GOG's Ultima IX has COM's functions from a DSHOW.DLL of its own, for films on the Windows of today */
	{ "DSHOW.DLL", ole32_fns, 0, 0 }, { "QUARTZ.DLL", quartz_fns, 1, 0 }, { "DPLAYX.DLL", dplayx_fns, 6, 0 },
	/* and its Total Annihilation WINMM's, for the music (music.c) */
	{ "WIN32.DLL", winmm_fns, 0, 0 },
	{ NULL, NULL, 0, 0 }
};

static int by_name(const void *a, const void *b) { return strcmp(((const struct fn *)a)->name, ((const struct fn *)b)->name); }
/* Our DLLs have an image each, at the same address in every program, as on Windows: programs count on that when they hand
 * each other the addresses of functions. It has a header, and for each function a few bytes that go on to it. */
#define IMAGES 0x77E00000u
#define SLOT 16
void dlls_place(void);
void dlls_place(void)
{
	u32 all = 0, at = 0;
	for (struct dll *d = dlls; d->name; d++)
		all += 4096 + (((u32)d->n * SLOT + 4095) & ~4095u);
	long p = Mxalloc((long)all + 4096, 3);
	if (p <= 0) return;
	u8 *b = (u8 *)((p + 4095) & ~4095L);
	memset(b, 0, all);
	if (trap_14_wlll(0x5614, (long)IMAGES, (long)b, (long)all) < 0) {         /* X_VMAP */
		(void)Mfree(p);
		return;                                 /* then they are where they are */
	}
	for (struct dll *d = dlls; d->name; d++) {
		u8 *h = b + at;
		u32 size = 4096 + (((u32)d->n * SLOT + 4095) & ~4095u);
		d->at = IMAGES + at;
		h[0] = 'M', h[1] = 'Z', h[60] = 64;
		memcpy(h + 64, "PE\0\0\x4C\1", 6);
		h[64 + 20] = 224;                       /* the optional header's size */
		*(u16 *)(void *)(h + 88) = 0x10B;
		*(u32 *)(void *)(h + 88 + 28) = d->at;
		*(u32 *)(void *)(h + 88 + 56) = size;
		for (int i = 0; i < d->n; i++) {        /* push ebp; mov ebp, esp; pop ebp; jmp */
			u8 *c = h + 4096 + i * SLOT;
			c[0] = 0x55, c[1] = 0x8B, c[2] = 0xEC, c[3] = 0x5D, c[4] = 0xE9;
			*(u32 *)(void *)(c + 5) = (u32)d->f[i].f - (d->at + 4096 + (u32)i * SLOT + 9);
		}
		at += size;
	}
}
static void join(struct dll *d, const struct fn *f, int n)
{
	struct fn *all = malloc((size_t)(d->n + n) * sizeof *all);
	if (!all) return;
	memcpy(all, d->f, (size_t)d->n * sizeof *all);
	memcpy(all + d->n, f, (size_t)n * sizeof *all);
	d->f = all, d->n += n;
}
void dlls_init(void);
void dlls_init(void)
{
	dlls[0].n = kernel32_n, dlls[1].n = user32_n, dlls[2].n = gdi32_n, dlls[3].n = advapi32_n;
	for (int i = 1; i < 5; i++)
		dlls[4 + i].n = others_n[i];
	dlls[10].n = version_n, dlls[11].n = ntdll_n, dlls[12].n = ntoskrnl_n;
	join(&dlls[0], more_fns, more_n);               /* these two are in several parts */
	join(&dlls[0], thread_fns, thread_n);
	join(&dlls[3], service_fns, service_n);
	dlls[4].n = others_n[0];
	join(&dlls[4], wave_fns, wave_n);
	join(&dlls[4], music_fns, music_n);
	for (struct dll *d = dlls; d->name; d++)
		if (d->f == wsock32_fns) d->n = wsock32_n;
		else if (d->f == ole32_fns) d->n = dlls[5].n;
		else if (d->f == winmm_fns) d->f = dlls[4].f, d->n = dlls[4].n;
	for (struct dll *d = dlls; d->name; d++)
		qsort(d->f, (size_t)d->n, sizeof *d->f, by_name);
}
