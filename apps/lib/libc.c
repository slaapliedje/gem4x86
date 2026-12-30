/* The little C library for gem4x86 programs: strings, printf to the console,
 * and __main, which turns the basepage's command tail into argc/argv. */
#include "tos.h"

struct basepage *_base;

size_t strlen(const char *s)
{
	const char *p = s;
	while (*p)
		p++;
	return (size_t)(p - s);
}

int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return (UBYTE)*a - (UBYTE)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
	for (; n; n--, a++, b++) {
		if (*a != *b)
			return (UBYTE)*a - (UBYTE)*b;
		if (!*a)
			break;
	}
	return 0;
}

int toupper(int c)
{
	return c >= 'a' && c <= 'z' ? c - 0x20 : c;
}

int stricmp(const char *a, const char *b)
{
	while (*a && toupper(*a) == toupper(*b))
		a++, b++;
	return toupper((UBYTE)*a) - toupper((UBYTE)*b);
}

char *strcpy(char *d, const char *s)
{
	char *r = d;
	while ((*d++ = *s++) != 0)
		;
	return r;
}

char *strcat(char *d, const char *s)
{
	strcpy(d + strlen(d), s);
	return d;
}

char *strncpy(char *d, const char *s, size_t n)
{
	size_t i = 0;
	for (; i < n && s[i]; i++)
		d[i] = s[i];
	for (; i < n; i++)
		d[i] = 0;
	return d;
}

char *strncat(char *d, const char *s, size_t n)
{
	char *e = d + strlen(d);
	while (n-- && *s)
		*e++ = *s++;
	*e = 0;
	return d;
}

char *strstr(const char *h, const char *n)
{
	size_t k = strlen(n);
	for (; *h; h++)
		if (!strncmp(h, n, k))
			return (char *)h;
	return k ? NULL : (char *)h;
}

char *strpbrk(const char *s, const char *set)
{
	for (; *s; s++)
		for (const char *t = set; *t; t++)
			if (*s == *t)
				return (char *)s;
	return NULL;
}

char *strchr(const char *s, int c)
{
	for (;; s++) {
		if (*s == (char)c)
			return (char *)s;
		if (!*s)
			return NULL;
	}
}

char *strrchr(const char *s, int c)
{
	const char *r = NULL;
	for (;; s++) {
		if (*s == (char)c)
			r = s;
		if (!*s)
			return (char *)r;
	}
}

void *memcpy(void *restrict d, const void *restrict s, size_t n)
{
	UBYTE *dp = d;
	const UBYTE *sp = s;
	while (n--)
		*dp++ = *sp++;
	return d;
}

void *memmove(void *d, const void *s, size_t n)
{
	UBYTE *dp = d;
	const UBYTE *sp = s;
	if (dp < sp)
		while (n--)
			*dp++ = *sp++;
	else
		while (n--)
			dp[n] = sp[n];
	return d;
}

void *memset(void *d, int c, size_t n)
{
	UBYTE *dp = d;
	while (n--)
		*dp++ = (UBYTE)c;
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

long atol(const char *s)
{
	long v = 0;
	int neg = *s == '-';
	if (neg || *s == '+')
		s++;
	while (*s >= '0' && *s <= '9')
		v = v * 10 + (*s++ - '0');
	return neg ? -v : v;
}

/* ---- printf ---------------------------------------------------------------- */
struct out {
	char *buf;
	size_t n, len;
};

static void emit(struct out *o, char c)
{
	if (o->len + 1 < o->n)
		o->buf[o->len] = c;
	o->len++;
}

int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap)
{
	struct out o = { buf, n, 0 };
	for (; *fmt; fmt++) {
		if (*fmt != '%') {
			emit(&o, *fmt);
			continue;
		}
		fmt++;
		bool left = false, zero = false;
		for (;; fmt++) {
			if (*fmt == '-')
				left = true;
			else if (*fmt == '0')
				zero = true;
			else
				break;
		}
		int width = 0;
		while (*fmt >= '0' && *fmt <= '9')
			width = width * 10 + (*fmt++ - '0');
		if (*fmt == 'l')
			fmt++;
		char tmp[12];
		const char *s = tmp;
		int len = 0;
		switch (*fmt) {
		case 's':
			s = va_arg(ap, const char *);
			if (!s)
				s = "(null)";
			len = (int)strlen(s);
			break;
		case 'c':
			tmp[0] = (char)va_arg(ap, int);
			len = 1;
			break;
		case 'd': case 'u': case 'x': case 'X': {
			ULONG v = va_arg(ap, ULONG);
			bool neg = *fmt == 'd' && (LONG)v < 0;
			if (neg)
				v = (ULONG)-(LONG)v;
			unsigned base = (*fmt == 'x' || *fmt == 'X') ? 16 : 10;
			char *p = tmp + sizeof tmp;
			do {
				*--p = "0123456789abcdef"[v % base];
				v /= base;
			} while (v);
			if (neg)
				*--p = '-';
			s = p;
			len = (int)(tmp + sizeof tmp - p);
			break;
		}
		case '%':
			tmp[0] = '%';
			len = 1;
			break;
		default:
			tmp[0] = '?';
			len = 1;
			break;
		}
		if (!left)
			for (int i = len; i < width; i++)
				emit(&o, zero ? '0' : ' ');
		for (int i = 0; i < len; i++)
			emit(&o, s[i]);
		if (left)
			for (int i = len; i < width; i++)
				emit(&o, ' ');
	}
	if (n)
		buf[o.len < n ? o.len : n - 1] = 0;
	return (int)o.len;
}

int snprintf(char *buf, size_t n, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int r = vsnprintf(buf, n, fmt, ap);
	va_end(ap);
	return r;
}

void putstr(const char *s)
{
	char line[256];
	size_t k = 0;
	for (; *s; s++) {
		if (*s == '\n')
			line[k++] = '\r';
		line[k++] = *s;
		if (k >= sizeof line - 2) {
			line[k] = 0;
			Cconws(line);
			k = 0;
		}
	}
	line[k] = 0;
	if (k)
		Cconws(line);
}

int printf(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	int r = vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	putstr(buf);
	return r;
}

/* ---- start-up ---------------------------------------------------------------- */
int main(int argc, char **argv, char **envp);   /* envp NULL: there is no environment here */
int __main(void);

int __main(void)
{
	static char tail[128];
	static char *argv[32];
	int argc = 0, n = (UBYTE)_base->p_cmdlin[0];
	if (n > 126)
		n = 126;
	memcpy(tail, _base->p_cmdlin + 1, (size_t)n);
	tail[n] = 0;
	argv[argc++] = "";                  /* TOS doesn't pass the program's name */
	for (char *p = tail; *p && argc < 31;) {
		while (*p == ' ' || *p == '\r' || *p == '\n')
			*p++ = 0;
		if (!*p)
			break;
		argv[argc++] = p;
		while (*p && *p != ' ' && *p != '\r' && *p != '\n')
			p++;
	}
	argv[argc] = NULL;
	return main(argc, argv, NULL);
}
