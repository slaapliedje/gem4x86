#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/panic.h>

/* "word=value" on the boot command line: the value (up to the next space,
 * copied into buf), or NULL. */
const char *cmdline_value(const char *word, char *buf, size_t size)
{
	const char *c = arch_cmdline();
	size_t n = 0;
	while (word[n])
		n++;
	while (*c) {
		while (*c == ' ')
			c++;
		size_t i = 0;
		while (i < n && c[i] == word[i])
			i++;
		if (i == n && c[n] == '=') {
			c += n + 1;
			for (i = 0; i + 1 < size && c[i] && c[i] != ' '; i++)
				buf[i] = c[i];
			buf[i] = '\0';
			return buf;
		}
		while (*c && *c != ' ')
			c++;
	}
	return NULL;
}

bool cmdline_has(const char *word)
{
	const char *c = arch_cmdline();
	size_t n = 0;
	while (word[n])
		n++;
	while (*c) {
		while (*c == ' ')
			c++;
		size_t i = 0;
		while (i < n && c[i] == word[i])
			i++;
		if (i == n && (c[n] == '\0' || c[n] == ' '))
			return true;
		while (*c && *c != ' ')
			c++;
	}
	return false;
}

extern ULONG trap2_user;                /* bios.c: an AES of its own has the screen; not any more */

_Noreturn void kpanic(const char *fmt, ...)
{
	va_list ap;
	trap2_user = 0;
	kputs("PANIC: ");
	va_start(ap, fmt);
	kvprintf(fmt, ap);
	va_end(ap);
	kputs("\n");
	if (cmdline_has("exit"))
		arch_exit(2);
	arch_halt();
}
