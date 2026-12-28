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
 * klib.c - freestanding helpers and the shared, lock-protected heap.
 */
#include "klib.h"

void *kmemcpy(void *d, const void *s, long n)
{
    char *dp = d; const char *sp = s;
    /* word copy when both aligned: the 68000 moves words twice as fast */
    if (!(((long)dp | (long)sp) & 1)) {
        long *dl = (long *)dp; const long *sl = (const long *)sp;
        while (n >= (long)(4 * sizeof(long))) { *dl++ = *sl++; *dl++ = *sl++; *dl++ = *sl++; *dl++ = *sl++; n -= 4 * sizeof(long); }
        while (n >= (long)sizeof(long)) { *dl++ = *sl++; n -= sizeof(long); }
        dp = (char *)dl; sp = (const char *)sl;
    }
    while (n-- > 0) *dp++ = *sp++;
    return d;
}

void *kmemmove(void *d, const void *s, long n)
{
    char *dp = d; const char *sp = s;
    if (dp <= sp || dp >= sp + n) return kmemcpy(d, s, n);
    dp += n; sp += n;
    while (n-- > 0) *--dp = *--sp;
    return d;
}

void *kmemset(void *d, int c, long n)
{
    unsigned char *p = d;
    while (n > 0 && ((long)p & 1)) { *p++ = (unsigned char)c; n--; }
    if (n >= (long)sizeof(long)) {
        unsigned long v = (unsigned char)c;
        unsigned long *l = (unsigned long *)p;
        v |= v << 8; v |= v << 16; v |= (v << 16) << 16;
        while (n >= (long)sizeof(long)) { *l++ = v; n -= sizeof(long); }
        p = (unsigned char *)l;
    }
    while (n-- > 0) *p++ = (unsigned char)c;
    return d;
}

long kstrlen(const char *s) { const char *p = s; while (*p) p++; return p - s; }
char *kstrcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++) != 0) ; return r; }
char *kstrcat(char *d, const char *s) { kstrcpy(d + kstrlen(d), s); return d; }

char *kstrncpy0(char *d, const char *s, long n)
{
    char *r = d;
    if (n <= 0) return d;
    while (--n > 0 && *s) *d++ = *s++;
    *d = 0;
    return r;
}

int kstrcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int ktoupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

int kstricmp(const char *a, const char *b)
{
    while (*a && ktoupper(*a) == ktoupper(*b)) { a++; b++; }
    return ktoupper((unsigned char)*a) - ktoupper((unsigned char)*b);
}

int kstrnicmp(const char *a, const char *b, long n)
{
    while (n > 0 && *a && ktoupper(*a) == ktoupper(*b)) { a++; b++; n--; }
    if (n == 0) return 0;
    return ktoupper((unsigned char)*a) - ktoupper((unsigned char)*b);
}

char *kstrchr(const char *s, int c)
{
    for (; *s; s++) if (*s == (char)c) return (char *)s;
    return c ? NULL : (char *)s;
}

char *kstrrchr(const char *s, int c)
{
    const char *r = NULL;
    for (; *s; s++) if (*s == (char)c) r = s;
    return (char *)r;
}

char *kitoa(long v, char *buf)
{
    char tmp[12]; int i = 0, neg = v < 0; char *p = buf;
    unsigned long u = neg ? -(unsigned long)v : (unsigned long)v;
    do { tmp[i++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (neg) *p++ = '-';
    while (i) *p++ = tmp[--i];
    *p = 0;
    return buf;
}

long katoi(const char *s)
{
    long v = 0; int neg = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

int rc_intersect(const GRECT *a, GRECT *b)
{
    WORD x1 = kmax(a->g_x, b->g_x), y1 = kmax(a->g_y, b->g_y);
    WORD x2 = kmin(a->g_x + a->g_w, b->g_x + b->g_w);
    WORD y2 = kmin(a->g_y + a->g_h, b->g_y + b->g_h);
    b->g_x = x1; b->g_y = y1; b->g_w = x2 - x1; b->g_h = y2 - y1;
    return x2 > x1 && y2 > y1;
}

int rc_inside(WORD x, WORD y, const GRECT *r)
{
    return x >= r->g_x && y >= r->g_y && x < r->g_x + r->g_w && y < r->g_y + r->g_h;
}

/* ------------------------------------------------------------- heap
 * First-fit free list with boundary sizes.  The arena is allocated once
 * by the server with MX_GLOBAL so every process may use the blocks.
 * Callers are user-mode processes, so the lock spins with Syield(); the
 * critical sections are a few dozen instructions long.                 */

typedef struct hblk { long size; struct hblk *next; } HBLK;  /* size incl. header, <0 = used */

static HBLK *heap_free;
static char *heap_base, *heap_end;
static volatile char heap_lock;
static volatile short heap_owner;

static void hlock(void)
{
    while (!tas_try(&heap_lock)) Syield();
    heap_owner = (short)Pgetpid();
}
static void hunlock(void) { heap_owner = -1; tas_release(&heap_lock); }

void kheap_reap(short deadpid)
{
    if (heap_lock && heap_owner == deadpid) hunlock();
}

int kheap_init(long size)
{
    heap_base = Mxalloc(size, MX_PREFTT | MX_GLOBAL);
    if ((long)heap_base <= 0) heap_base = Malloc(size);
    if ((long)heap_base <= 0) return 0;
    heap_end = heap_base + size;
    heap_free = (HBLK *)heap_base;
    heap_free->size = size;
    heap_free->next = NULL;
    heap_owner = -1;
    return 1;
}

void *kalloc(long n)
{
    HBLK **pp, *b;
    n = (n + sizeof(HBLK) + 3) & ~3L;
    hlock();
    for (pp = &heap_free; (b = *pp) != NULL; pp = &b->next) {
        if (b->size >= n) {
            if (b->size - n >= (long)sizeof(HBLK) + 16) {   /* split */
                HBLK *r = (HBLK *)((char *)b + n);
                r->size = b->size - n;
                r->next = b->next;
                *pp = r;
                b->size = n;
            } else {
                *pp = b->next;
            }
            b->size = -b->size;
            hunlock();
            return b + 1;
        }
    }
    hunlock();
    return NULL;
}

void *kcalloc(long n)
{
    void *p = kalloc(n);
    if (p) kmemset(p, 0, n);
    return p;
}

void kfree(void *p)
{
    HBLK *b, **pp, *prev = NULL;
    if (!p) return;
    b = (HBLK *)p - 1;
    if ((char *)b < heap_base || (char *)b >= heap_end || b->size >= 0) return;
    b->size = -b->size;
    hlock();
    /* address-ordered insert, then coalesce with neighbours */
    for (pp = &heap_free; *pp && *pp < b; pp = &(*pp)->next) prev = *pp;
    b->next = *pp;
    *pp = b;
    if (b->next && (char *)b + b->size == (char *)b->next) {
        b->size += b->next->size;
        b->next = b->next->next;
    }
    if (prev && (char *)prev + prev->size == (char *)b) {
        prev->size += b->size;
        prev->next = b->next;
    }
    hunlock();
}

long kheap_free(void)
{
    long t = 0; HBLK *b;
    hlock();
    for (b = heap_free; b; b = b->next) t += b->size;
    hunlock();
    return t;
}
