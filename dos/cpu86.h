/* dos/cpu86.h: an x86 processor in C, for the DOS runner where there is no virtual 8086 mode (gem4pi's ARM). */
#ifndef CPU86_H
#define CPU86_H
#include <tos/vm86.h>

/* No x86 under the runner (gem4pi's ARM, dos4v4's 68080): this is its processor, and nothing of a PC is there (no card
 * to open to the program, no descriptor tables to look at). On the PC the kernel's virtual 8086 mode is, and this only
 * for flat real mode. */
#if !defined(__i386__) && !defined(__x86_64__)
#define CPU86_SOFT 1
#endif

/* What X_VM86 does on the PC (arch/pc/v86.c): runs the program from u's registers until something is to be done for it,
 * and returns why (VM_INSN, VM_TICK, VM_IRQ, VM_TRAP, VM_PAGE), in real or protected mode (u->pm). */
long cpu86_run(struct vm86 *u);

/* The same for a while, for a real-mode program whose segments reach 4 GB ("flat real mode"), from an instruction that
 * virtual 8086 mode refused; on the PC too */
long cpu86_flat(struct vm86 *u);

/* X_VMLDT: descriptor n of the program's table, below VM_NLDT; 0, 0 empties it */
void cpu86_ldt(unsigned int n, unsigned int lo, unsigned int hi);

/* X_VMEMS: the 64 KB at v (an address in u->mem) are the four 16 KB pages at p[0..3]; 0: what was there */
void cpu86_ems(unsigned int v, const unsigned int *p);

/* The memory that protected-mode programs may reach, where a host, not TOS, has it (dos4v4): set before the first
 * cpu86_run, TOS's _membot and phystop aren't asked */
void cpu86_bounds(unsigned int lo, unsigned int hi);
/* x86jit.c, with CPU86_JIT: the block cache on (1, the default) or off; its counts (blocks and records made,
 * instructions run by records, of those by exec1) */
void cpu86_jit(int on);
void cpu86_jit_stats(unsigned long *s);

/* what it needs from its runner: the 200 Hz timer */
unsigned int hz200(void);
#endif
