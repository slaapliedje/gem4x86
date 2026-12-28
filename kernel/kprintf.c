/* Minimal printf for the kernel console: %c %s %d %i %u %x %X %p %%,
 * with flags '0' and '-', a width, and the 'l' length modifier (a no-op on ILP32). */
#include <tos/arch.h>
#include <tos/kprintf.h>

void kputs(const char *s)
{
	while (*s)
		arch_putc((unsigned char)*s++);
}

static void pad(int n, char c)
{
	while (n-- > 0)
		arch_putc(c);
}

static void emit_num(ULONG v, unsigned base, bool upper, bool neg, int width, bool zero, bool left)
{
	char buf[12];
	int n = 0;
	const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

	do {
		buf[n++] = digits[v % base];
		v /= base;
	} while (v);
	int len = n + (neg ? 1 : 0);
	if (!left && !zero)
		pad(width - len, ' ');
	if (neg)
		arch_putc('-');
	if (!left && zero)
		pad(width - len, '0');
	while (n)
		arch_putc(buf[--n]);
	if (left)
		pad(width - len, ' ');
}

void kvprintf(const char *fmt, va_list ap)
{
	for (; *fmt; fmt++) {
		if (*fmt != '%') {
			arch_putc((unsigned char)*fmt);
			continue;
		}
		bool zero = false, left = false;
		int width = 0;
		for (;; fmt++) {
			if (fmt[1] == '0')
				zero = true;
			else if (fmt[1] == '-')
				left = true;
			else
				break;
		}
		while (fmt[1] >= '0' && fmt[1] <= '9')
			width = width * 10 + (*++fmt - '0');
		while (fmt[1] == 'l')
			fmt++;
		switch (*++fmt) {
		case 'c':
			arch_putc(va_arg(ap, int));
			break;
		case 's': {
			const char *s = va_arg(ap, const char *);
			if (!s)
				s = "(null)";
			int len = 0;
			while (s[len])
				len++;
			if (!left)
				pad(width - len, ' ');
			kputs(s);
			if (left)
				pad(width - len, ' ');
			break;
		}
		case 'd':
		case 'i': {
			LONG v = va_arg(ap, LONG);
			ULONG u = v < 0 ? 0u - (ULONG)v : (ULONG)v;
			emit_num(u, 10, false, v < 0, width, zero, left);
			break;
		}
		case 'u':
			emit_num(va_arg(ap, ULONG), 10, false, false, width, zero, left);
			break;
		case 'x':
		case 'X':
			emit_num(va_arg(ap, ULONG), 16, *fmt == 'X', false, width, zero, left);
			break;
		case 'p':
			kputs("0x");
			emit_num((ULONG)(uintptr_t)va_arg(ap, void *), 16, false, false, 8, true, false);
			break;
		case '%':
			arch_putc('%');
			break;
		case '\0':
			return;
		default:
			arch_putc('%');
			arch_putc((unsigned char)*fmt);
			break;
		}
	}
}

void kprintf(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	kvprintf(fmt, ap);
	va_end(ap);
}
