/* Random bytes for secrets: kernel/random.c. In programs: U:\DEV\RANDOM and URANDOM. */
#ifndef TOS_RANDOM_H
#define TOS_RANDOM_H
#include <tos/types.h>
void random_event(ULONG v);             /* something whose moment nobody can know; from an interrupt */
void random_bytes(void *p, ULONG n);
ULONG arch_random(int i);               /* the i-th of eight words from the machine at the first use (its own generator, clock) */
#endif
