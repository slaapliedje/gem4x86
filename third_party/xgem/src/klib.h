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
 * klib.h - minimal freestanding runtime for XGEM.
 *
 * AES code executes inside whichever client process made the call, so it
 * must never touch MiNTLib state (errno, stdio, malloc heaps that belong
 * to the caller).  Everything here is stateless except the shared heap,
 * which lives in global memory owned by the XGEM server process.
 */
#ifndef KLIB_H
#define KLIB_H

#include "sysdep.h"

void  *kmemcpy(void *d, const void *s, long n);
void  *kmemmove(void *d, const void *s, long n);
void  *kmemset(void *d, int c, long n);
long   kstrlen(const char *s);
char  *kstrcpy(char *d, const char *s);
char  *kstrncpy0(char *d, const char *s, long n);   /* always terminates */
char  *kstrcat(char *d, const char *s);
int    kstrcmp(const char *a, const char *b);
int    kstricmp(const char *a, const char *b);
int    kstrnicmp(const char *a, const char *b, long n);
char  *kstrrchr(const char *s, int c);
char  *kstrchr(const char *s, int c);
int    ktoupper(int c);
char  *kitoa(long v, char *buf);
long   katoi(const char *s);

/* shared heap (global memory, usable from any process) */
int    kheap_init(long size);
void  *kalloc(long n);
void  *kcalloc(long n);
void   kfree(void *p);
long   kheap_free(void);
void   kheap_reap(short deadpid);   /* release heap lock held by a dead pid */

static inline WORD kmin(WORD a, WORD b) { return a < b ? a : b; }
static inline WORD kmax(WORD a, WORD b) { return a > b ? a : b; }

int rc_intersect(const GRECT *a, GRECT *b);   /* b = a ∩ b, 1 if non-empty */
int rc_inside(WORD x, WORD y, const GRECT *r);

#endif
