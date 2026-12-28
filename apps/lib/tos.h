/* The little C library for gem4x86 programs (apps/lib). */
#ifndef APPS_TOS_H
#define APPS_TOS_H

#include <stddef.h>
#include <stdarg.h>
#include <tos/types.h>
#include <tos/gemdos.h>

extern struct basepage *_base;
extern int _app;                        /* 0 in a desk accessory */

LONG trap2(LONG d0, void *d1);          /* trap #2: VDI (0x73) and AES (0xC8) */

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
int stricmp(const char *a, const char *b);
char *strcpy(char *d, const char *s);
char *strcat(char *d, const char *s);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
void *memcpy(void *restrict d, const void *restrict s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
int toupper(int c);
long atol(const char *s);

int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
int snprintf(char *buf, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void putstr(const char *s);             /* "\n" becomes "\r\n" for the console */

#endif
