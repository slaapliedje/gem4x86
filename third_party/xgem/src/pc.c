/*
 * XGEM - Copyright (C) 2026 Francis C Bullen
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.  It is distributed WITHOUT ANY WARRANTY; see
 * the file COPYING for details.
 */
/*
 * pc.c - the PC version (XGEM_PC), for gem4x86.
 *
 * gem4x86 is a TOS for the PC with MiNT's calls: traps are interrupts, the
 * arguments are 32-bit each, and the machine is little-endian.
 *
 * Screen: each workspace draws in ordinary memory, 16 bits a pixel (565, as
 * the Falcon's true colour), and pc_present() puts together what the display
 * shows from them, line by line, on the vertical blank.  So any line can come
 * from any workspace, which is all that draggable screens need.  A copy of
 * the display is kept, and only lines that changed go to the graphics card.
 *
 * With a card whose drawing engine gem4x86 knows (X_SCREEN), the workspaces
 * live in the card's memory, below the display: the engine draws in them
 * (vdi_rast.c) and puts the display together, and the processor hardly
 * notices.  Workspaces that don't fit there are in ordinary memory still.
 *
 * Traps: vector 34 (trap #2) is a function (d0, d1) that gem4x86 calls in
 * supervisor mode: the VDI.  Vector 0x122 takes AES calls: gem4x86 returns
 * from the trap into it, in user mode, in the caller's process and with its
 * stack as if it had been called - what aes_user does in traps.S.
 */
#ifdef XGEM_PC
#include "aes.h"

long _stksize = 65536L;                 /* the server's stack (MiNTLib) */
void *_crt_basepage;

#define PC_MAXW 2048
WORD pc_w, pc_h;                        /* the display, for vdi_scr.c */
static UBYTE *pc_base;
static long   pc_pitch;
static long   sh_pitch;                 /* of pc_shadow: always 16 bits a pixel */
static WORD   pc_deep;                  /* the display has 32 bits a pixel: put_line() converts */
static UBYTE *pc_shadow;                /* what the card shows now */
volatile WORD pc_dirty;                 /* something was drawn */
volatile WORD pc_lent;
volatile WORD pc_repaint;               /* the server is to have every workspace drawn */
static WORD   pc_idle;
static ULONG  vram_first;               /* where workspaces begin in the card */
static long load_modes(void);
PCSCREEN      pc_scr;                   /* .fill etc. NULL: no engine */
#define X_SCREEN 0x5609
#define X_SCRLEND 0x560A

/* The mode: from the kernel, or from the VDI in the ROM (an older one), before XGEM's takes its place. */
int pc_probe(void)
{
    static WORD contrl[12], in[128], pts[16], out[128], pout[128];
    WORD i, planes;
    static VDIPB pb;
    extern long trap2(long d0, void *d1);
    pb.contrl = contrl; pb.intin = in; pb.ptsin = pts; pb.intout = out; pb.ptsout = pout;
    extern long __x86_trap14(long op, ...);             /* MiNTLib */
    pc_scr.size = sizeof pc_scr;
    if (__x86_trap14(X_SCREEN, &pc_scr) == 1) {
        pc_w = (WORD)pc_scr.width; pc_h = (WORD)pc_scr.height;
        planes = (WORD)pc_scr.bpp;
        goto known;
    }
    for (i = 0; i < 10; i++) in[i] = 1;
    in[10] = 2;
    contrl[0] = 1; contrl[3] = 11;                              /* v_opnwk */
    trap2(0x73, &pb);
    if (!contrl[6]) return 0;
    pc_w = out[0] + 1; pc_h = out[1] + 1;
    contrl[0] = 102; contrl[1] = 0; contrl[3] = 1; in[0] = 1;   /* vq_extnd */
    trap2(0x73, &pb);
    planes = out[4];
known:
    pc_base = (UBYTE *)Physbase();
    pc_pitch = pc_w * 2L;
    pc_deep = planes == 32;
    if ((planes != 16 && !pc_deep) || pc_w > PC_MAXW) {
        Cconws("XGEM: the PC version needs a 16- or 32-bit colour screen (fb=640x480x16)\r\n");
        return 0;
    }
    {
        pc_scr.size = sizeof pc_scr;
        if (__x86_trap14(X_SCREEN, &pc_scr) != 1 || pc_scr.bpp != planes || pc_scr.base != pc_base)
            kmemset(&pc_scr, 0, sizeof pc_scr);
        else pc_pitch = pc_scr.pitch;
        if (pc_deep) {                                  /* the engine and the modes are for 16 bits */
            const volatile LONG *lent = pc_scr.lent;
            if (!pc_scr.pitch) pc_pitch = pc_w * 4L;
            kmemset(&pc_scr, 0, sizeof pc_scr);
            pc_scr.lent = lent;
        }
        sh_pitch = pc_deep ? pc_w * 2L : pc_pitch;
        Supexec(load_modes);
    }
    pc_shadow = (UBYTE *)Mxalloc((long)vram_first, MX_PREFTT | MX_GLOBAL);
    if ((long)pc_shadow <= 0) return 0;
    kmemset(pc_shadow, 0x5A, sh_pitch * pc_h);
    return 1;
}

/* Room for a workspace in the card; NULL if there is none. The start of the
 * card's memory is the display's, large enough for every mode. */
UWORD *pc_vram(long bytes, long *voff)
{
    ULONG at = vram_first, end;
    WORD i, again = 1;
    *voff = -1;
    if (!pc_scr.copy) return NULL;
    bytes = (bytes + 4095) & ~4095L;
    while (again) {                             /* the first gap that holds it */
        again = 0;
        for (i = 0; i < XG_MAXWS; i++) {
            const SURFACE *s = &g_surf[i];
            if (!s->exists || s->voff < 0) continue;
            end = (ULONG)s->voff + (((ULONG)s->bpl * s->h + 4095) & ~4095UL);
            if (at < end && (ULONG)s->voff < at + (ULONG)bytes) { at = end; again = 1; }
        }
    }
    if (at + (ULONG)bytes > PC_SAVE) return NULL;
    *voff = (long)at;
    return (UWORD *)(void *)(pc_scr.base + at);
}

/* -------------------------------------------------------------- modes */
#define MAXMODES 40
static WORD modes[MAXMODES + 1][2], nmodes;     /* [0]: the one at the start */

static long load_modes(void)                    /* supervisor */
{
    long w, h, most = pc_pitch * pc_h;
    modes[0][0] = pc_w; modes[0][1] = pc_h;
    if (pc_scr.mode)
        while (nmodes < MAXMODES && pc_scr.mode(nmodes, &w, &h)) {
            if (w > PC_MAXW) break;
            nmodes++;
            modes[nmodes][0] = (WORD)w; modes[nmodes][1] = (WORD)h;
            /* leave room for some workspaces in the card besides the largest display */
            if (w * h * 2 * 3 > (long)pc_scr.memory) { nmodes--; break; }
            if (w * h * 2 > most) most = w * h * 2;
        }
    vram_first = ((ULONG)most + 65535) & ~65535UL;
    return 0;
}

WORD pc_mode_count(void) { return nmodes ? nmodes : 1; }

int pc_mode(WORD i, WORD *w, WORD *h)
{
    if (i < 0 || i > nmodes) return 0;
    *w = modes[i][0]; *h = modes[i][1];
    return 1;
}

static WORD want_w, want_h, bad_w, bad_h;
static long switch_mode(void)                   /* supervisor, not in an interrupt */
{
    extern long __x86_trap14(long op, ...);
    if (!pc_scr.set || !pc_scr.set(want_w, want_h)) {
        bad_w = want_w; bad_h = want_h;         /* not again and again */
        pc_scr.set(pc_w, pc_h);
        pc_dirty = 1;
        return 0;
    }
    __x86_trap14(X_SCREEN, &pc_scr);
    pc_pitch = sh_pitch = pc_scr.pitch;
    pc_w = want_w; pc_h = want_h;
    kmemset(pc_shadow, 0x5A, sh_pitch * pc_h);
    pc_dirty = 1;
    return 1;
}

/* The server, between other things: when one workspace has the whole display,
 * the display takes its size.  While several are to be seen the mode stays. */
void pc_follow(void)
{
    WORD ws = g_band_ws[0];
    const SURFACE *s;
    if (pc_lent || !pc_scr.set || g_nbands != 1 || ws < 0 || ws >= XG_MAXWS || g_front_req >= 0) return;
    s = &g_surf[ws];
    if (!s->exists || (s->dw == pc_w && s->dh == pc_h) || (s->dw == bad_w && s->dh == bad_h)) return;
    want_w = s->dw; want_h = s->dh;
    Supexec(switch_mode);
}

/* 565 as 888, white staying white */
static ULONG deep(UWORD p)
{
    ULONG red = p >> 11, green = (p >> 5) & 63, blue = p & 31;
    return (red << 3 | red >> 2) << 16 | (green << 2 | green >> 4) << 8 | (blue << 3 | blue >> 2);
}

/* one display line, if it is not there already */
static void put_line(WORD y, const ULONG *src)
{
    ULONG *old = (ULONG *)(pc_shadow + y * sh_pitch);
    volatile ULONG *dst = (volatile ULONG *)(pc_base + y * pc_pitch);
    WORD i, n = pc_w / 2, a, b;
    for (a = 0; a < n && old[a] == src[a]; a++) ;
    if (a == n) return;
    for (b = n - 1; old[b] == src[b]; b--) ;
    if (pc_deep) {
        for (i = a; i <= b; i++) {
            ULONG two = old[i] = src[i];                /* the left one is the low half */
            dst[2 * i] = deep((UWORD)two);
            dst[2 * i + 1] = deep((UWORD)(two >> 16));
        }
        return;
    }
    for (i = a; i <= b; i++) dst[i] = old[i] = src[i];
}

/* VBL: show the bands.  Programs that write to the screen memory themselves
 * tell nobody, so look every few frames in any case. */
void pc_present(void)
{
    static ULONG blank[PC_MAXW / 2];
    static WORD was[2 * XG_MAXWS + 4], nwas, by_engine;
    WORD k, y, now[2 * XG_MAXWS + 4], n = 0, moved;
    static WORD was_lent;

    if (pc_lent) { was_lent = 1; return; }
    if (was_lent) {                             /* ours again: whatever is on it is not */
        was_lent = 0;
        kmemset(pc_shadow, 0x5A, sh_pitch * pc_h);
        pc_dirty = 1;
        if (pc_scr.copy) {                      /* the card's memory may have been cleared */
            for (k = 0; k < XG_MAXWS; k++)
                if (g_surf[k].voff >= 0) g_surf[k].cur_on = 0;
            pc_repaint = 1;
        }
    }

    for (k = 0; k < g_nbands; k++) {            /* did a screen move? */
        now[n++] = g_band_ws[k];
        now[n++] = g_band_line[k];
    }
    moved = n != nwas;
    for (k = 0; k < n; k++) { if (!moved && was[k] != now[k]) moved = 1; }
    if (!moved && !pc_dirty && ++pc_idle < 8) return;
    pc_dirty = 0; pc_idle = 0;
    for (k = 0; k < g_nbands; k++) {
        WORD ws = g_band_ws[k], y0 = g_band_line[k], y1 = g_band_line[k + 1], w, h, row = 0;
        const SURFACE *s = ws >= 0 && g_surf[ws].exists ? &g_surf[ws] : NULL;
        if (s) row = y0 - g_top[ws];
        /* a workspace of another size: what of it fits, and black around it */
        w = s ? kmin(pc_w, s->w) : 0;
        h = s ? kmax(0, kmin(y1 - y0, s->h - row)) : 0;
        if (pc_scr.copy) {
            int ok = 1;
            by_engine = 1;                      /* pc_shadow is not what the card shows */
            if (h > 0 && s->voff >= 0)
                ok = pc_scr.copy(s->voff, s->bpl, 0, row, 0, pc_pitch, 0, y0, w, h, 0) != 0;
            else for (y = 0; y < h; y++) {      /* this one is in ordinary memory */
                const ULONG *f = (const ULONG *)((const UBYTE *)s->base + (long)(row + y) * s->bpl);
                volatile ULONG *t = (volatile ULONG *)(pc_base + (y0 + y) * pc_pitch);
                WORD x;
                for (x = 0; x < w / 2; x++) t[x] = f[x];
            }
            if (ok && h > 0 && w < pc_w) ok = pc_scr.fill(0, pc_pitch, w, y0, pc_w - w, h, 0, 0) != 0;
            if (ok && y0 + h < y1) ok = pc_scr.fill(0, pc_pitch, 0, y0 + h, pc_w, y1 - y0 - h, 0, 0) != 0;
            if (!ok) { pc_dirty = 1; return; }  /* the engine is in the middle of something */
            continue;
        }
        if (by_engine) { kmemset(pc_shadow, 0x5A, sh_pitch * pc_h); by_engine = 0; }
        for (y = y0; y < y1; y++) {
            const ULONG *f = blank;
            static ULONG part[PC_MAXW / 2];
            if (y - y0 < h) {
                f = (const ULONG *)((const UBYTE *)s->base + (long)(row + y - y0) * s->bpl);
                if (w < pc_w) {
                    kmemset(part + w / 2, 0, (long)(pc_w - w) * 2);
                    kmemcpy(part, f, w * 2L);
                    f = part;
                }
            }
            put_line(y, f);
        }
    }
    for (k = 0; k < n; k++) was[k] = now[k];
    nwas = n;
}

/* X_SCRLEND: a program that writes to the screen itself has all of it until it
 * ends.  1: take it (for a program about to start), 2: back, 4: it is pid's */
long pc_lend(WORD op, long arg)
{
    extern long __x86_trap14(long operation, ...);
    long r;
    if (!pc_scr.lent) return 0;
    r = __x86_trap14(X_SCRLEND, (long)op, arg);
    if (op == 1 && r) pc_lent = 1;              /* (from now on, not from the next VBL) */
    return r;
}

void asm_call_vector(void (*fn)(void), WORD d0, WORD d1)
{
    ((void (*)(long, long))fn)(d0, d1);
}

/* ------------------------------------------------------------ vectors */
#define VEC_TRAP2     34
#define VEC_TRAP2_AES 0x122
static void *old_vdi, *old_aes, *old_mouse;

static long pc_trap2(long d0, long d1)
{
    if (d0 == 0x73) {
        WORD op = ((VDIPB *)d1)->contrl[0];
        vdi_dispatch((VDIPB *)d1);
        /* what draws: clear, escapes, output, copies, fills, cursor on and off */
        if (op == 3 || op == 5 || (op >= 6 && op <= 11) || op == 103 || op == 109 || op == 114
            || op == 121 || op == 122 || op == 123)
            pc_dirty = 1;
        return 0;
    }
    if (d0 == 0xC8 || d0 == 0xC9) return aes_entry(d0, (AESPB *)d1);     /* from supervisor mode */
    return ((long (*)(long, long))old_vdi)(d0, d1);
}

static void **vbl_queue(void) { return *(void ***)SYS_VBLQUEUE; }

void pc_old_mouse(const char *pkt) { ((void (*)(const char *))old_mouse)(pkt); }

long pc_install(void)                   /* supervisor */
{
    _KBDVECS *kv = Kbdvbase();
    void **q = vbl_queue();
    WORD n = *(volatile WORD *)SYS_NVBLS, i;
    old_vdi = (void *)Setexc(VEC_TRAP2, (void (*)(void))pc_trap2);
    old_aes = (void *)Setexc(VEC_TRAP2_AES, (void (*)(void))aes_entry);
    old_mouse = (void *)kv->mousevec;
    {   static UBYTE par[4] = { 0, 1, 1, 1 };
        Initmous(1, par, (void *)scr_mouse_packet);     /* the kernel's VDI has done that, if there is one */
    }
    kv->mousevec = (void *)scr_mouse_packet;
    for (i = 1; i < n; i++)
        if (q[i] == NULL) { q[i] = (void *)scr_vbl; break; }
    return 0;
}

long pc_uninstall(void)                 /* supervisor */
{
    _KBDVECS *kv = Kbdvbase();
    void **q = vbl_queue();
    WORD n = *(volatile WORD *)SYS_NVBLS, i;
    Setexc(VEC_TRAP2, (void (*)(void))old_vdi);
    Setexc(VEC_TRAP2_AES, (void (*)(void))old_aes);
    kv->mousevec = old_mouse;
    for (i = 0; i < n; i++) if (q[i] == (void *)scr_vbl) q[i] = NULL;
    return 0;
}

/* ---------------------------------------------------------- resources
 * .RSC files are big-endian.  Turned round once, before the addresses in
 * them are fixed up; an image used by two icons is turned round once too. */
static void sw(void *p, long n)
{
    UWORD *w = p;
    for (; n > 0; n--, w++) *w = (UWORD)(*w << 8 | *w >> 8);
}
static void sl(void *p)
{
    UWORD *w = p, t;
    sw(p, 2);
    t = w[0]; w[0] = w[1]; w[1] = t;
}

static void image(char *base, LONG off, long words)
{
    static LONG seen[256];
    static WORD nseen;
    WORD i;
    if (!base) { nseen = 0; return; }           /* a new file */
    for (i = 0; i < nseen; i++) if (seen[i] == off) return;
    if (nseen < 256) seen[nseen++] = off;
    sw(base + off, words);
}

void pc_rsc_swap(char *base)
{
    RSHDR *h = (RSHDR *)base;
    WORD i;
    LONG *l;
    if ((UWORD)h->rsh_object == sizeof(RSHDR) || (h->rsh_vrsn & ~4) == 0) {
        if ((h->rsh_vrsn & 0xFF00) == 0 && (UWORD)h->rsh_object <= 0x2400 && (h->rsh_object & 0xFF) == 0x24)
            return;                             /* it is in our order already */
    }
    sw(h, sizeof(RSHDR) / 2);
    image(NULL, 0, 0);
    for (i = 0; i < h->rsh_nted; i++) {
        TEDINFO *t = (TEDINFO *)(base + (UWORD)h->rsh_tedinfo) + i;
        sl(&t->te_ptext); sl(&t->te_ptmplt); sl(&t->te_pvalid); sw(&t->te_font, 8);
    }
    for (i = 0; i < h->rsh_nib; i++) {
        ICONBLK *b = (ICONBLK *)(base + (UWORD)h->rsh_iconblk) + i;
        sl(&b->ib_pmask); sl(&b->ib_pdata); sl(&b->ib_ptext); sw(&b->ib_char, 11);
        image(base, (LONG)b->ib_pmask, (long)b->ib_wicon / 16 * b->ib_hicon);
        image(base, (LONG)b->ib_pdata, (long)b->ib_wicon / 16 * b->ib_hicon);
    }
    for (i = 0; i < h->rsh_nbb; i++) {
        BITBLK *b = (BITBLK *)(base + (UWORD)h->rsh_bitblk) + i;
        sl(&b->bi_pdata); sw(&b->bi_wb, 5);
        image(base, (LONG)b->bi_pdata, (long)b->bi_wb / 2 * b->bi_hl);
    }
    l = (LONG *)(base + (UWORD)h->rsh_trindex);
    for (i = 0; i < h->rsh_ntree; i++) sl(l + i);
    l = (LONG *)(base + (UWORD)h->rsh_frstr);
    for (i = 0; i < h->rsh_nstring; i++) sl(l + i);
    l = (LONG *)(base + (UWORD)h->rsh_frimg);
    for (i = 0; i < h->rsh_nimages; i++) sl(l + i);
    for (i = 0; i < h->rsh_nobs; i++) {
        OBJECT *o = (OBJECT *)(base + (UWORD)h->rsh_object) + i;
        sw(o, 6); sl(&o->ob_spec); sw(&o->ob_x, 4);
    }
}
#endif
