#ifndef TOS_PANIC_H
#define TOS_PANIC_H

#include <tos/types.h>

/* Print "PANIC: <msg>" and stop: leaves QEMU with status 2*2+1 when the boot
 * command line has "exit", otherwise halts so the screen stays readable. */
_Noreturn void kpanic(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

bool cmdline_has(const char *word);
const char *cmdline_value(const char *word, char *buf, size_t size);   /* word=value */

#endif
