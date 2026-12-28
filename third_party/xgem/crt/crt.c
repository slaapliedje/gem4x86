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
 * crt.c - argument/environment set-up and the few C library functions the
 * XGEM programs use (gcc may also call memcpy/memset/memmove itself).
 */
#include <osbind.h>

void *_crt_basepage;
extern int main(int argc, char **argv, char **envp);

#define MAXARGS 16
#define MAXENV  64

static char *argv_[MAXARGS + 1];
static char *envp_[MAXENV + 1];
static char  cmdbuf[128];

/* a.out gcc calls __main() at the top of main() to run constructors;
 * the XGEM programs have none */
void __main(void) {}

int _crt_main(void)
{
    char *bp = (char *)_crt_basepage;
    char *env = *(char **)(bp + 0x2C);
    char *cmd = bp + 0x80;
    int argc = 0, ne = 0, n, i;
    char *argvstr = 0;

    /* environment; the Atari ARGV scheme puts the full argument list
     * after an "ARGV=" entry */
    while (env && *env && ne < MAXENV) {
        if (env[0] == 'A' && env[1] == 'R' && env[2] == 'G' && env[3] == 'V' && env[4] == '=') {
            argvstr = env;
            break;
        }
        envp_[ne++] = env;
        while (*env) env++;
        env++;
    }
    envp_[ne] = 0;

    if (argvstr) {
        while (*argvstr) argvstr++;
        argvstr++;
        while (*argvstr && argc < MAXARGS) {
            argv_[argc++] = argvstr;
            while (*argvstr) argvstr++;
            argvstr++;
        }
    } else {
        argv_[argc++] = "";
        n = (unsigned char)cmd[0];
        if (n > 125) n = 125;
        for (i = 0; i < n; i++) cmdbuf[i] = cmd[1 + i];
        cmdbuf[n] = 0;
        for (i = 0; i < n && argc < MAXARGS; ) {
            while (i < n && cmdbuf[i] == ' ') cmdbuf[i++] = 0;
            if (i >= n) break;
            argv_[argc++] = &cmdbuf[i];
            while (i < n && cmdbuf[i] != ' ') i++;
        }
    }
    argv_[argc] = 0;
    return main(argc, argv_, envp_);
}

/* ------------------------------------------------------------ libc */
typedef unsigned long size_t;

void *memcpy(void *d, const void *s, size_t n)
{
    char *dp = d; const char *sp = s;
    if (!(((long)dp | (long)sp) & 1)) {
        long *dl = (long *)dp; const long *sl = (const long *)sp;
        while (n >= 4) { *dl++ = *sl++; n -= 4; }
        dp = (char *)dl; sp = (const char *)sl;
    }
    while (n--) *dp++ = *sp++;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    char *dp = d; const char *sp = s;
    if (dp <= sp || dp >= sp + n) return memcpy(d, s, n);
    dp += n; sp += n;
    while (n--) *--dp = *--sp;
    return d;
}

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}

size_t strlen(const char *s) { const char *p = s; while (*p) p++; return p - s; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++) != 0) ; return r; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }

char *strncpy(char *d, const char *s, size_t n)
{
    char *r = d;
    while (n && *s) { *d++ = *s++; n--; }
    while (n--) *d++ = 0;
    return r;
}

char *strncat(char *d, const char *s, size_t n)
{
    char *r = d;
    d += strlen(d);
    while (n-- && *s) *d++ = *s++;
    *d = 0;
    return r;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b) return (unsigned char)*a - (unsigned char)*b;
        if (!*a) return 0;
    }
    return 0;
}

char *strchr(const char *s, int c)
{
    for (; *s; s++) if (*s == (char)c) return (char *)s;
    return c ? 0 : (char *)s;
}

char *strrchr(const char *s, int c)
{
    const char *r = 0;
    for (; *s; s++) if (*s == (char)c) r = s;
    return (char *)r;
}

char *strstr(const char *h, const char *n)
{
    size_t ln = strlen(n);
    if (!ln) return (char *)h;
    for (; *h; h++) if (*h == *n && !strncmp(h, n, ln)) return (char *)h;
    return 0;
}
