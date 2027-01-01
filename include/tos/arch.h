/* The seam between the portable core and a hardware back end.
 * Back ends: arch/pc (bare metal, Multiboot) and arch/hosted (32-bit Linux process). */
#ifndef TOS_ARCH_H
#define TOS_ARCH_H

#include <tos/types.h>

#define TOSX_VERSION "0.4.2"

void arch_init(void);
void arch_report(void);                /* boot word "report": what this machine has, to C:\\HWINFO.TXT */
void arch_work(void);                  /* a program waits for input: a moment for the remote link (arch/pc/net) */
void arch_irq_on(void);                /* start interrupts (timer tick) */
void arch_putc(int c);
void arch_logc(int c);            /* the log only (debugcon / stdout), not the screen */                 /* console output, '\n' handled by the back end */
const char *arch_name(void);
const char *arch_cmdline(void);        /* boot command line, "" if none */
void arch_memory(void);                /* set sv.membot/memtop/phystop from the machine */
void arch_disks(void);                 /* disk_register() each unit */
void arch_cookies(void);               /* add the platform's cookies (_MCH, _X86, ...) */
ULONG arch_gettime(void);              /* XBIOS Gettime: DOS date << 16 | DOS time */
void arch_settime(ULONG t);
_Noreturn void arch_exit(int code);    /* leave the machine/emulator with a status */
_Noreturn void arch_halt(void);        /* stop here, keep the screen */
_Noreturn void arch_reboot(bool cold);  /* Ctrl-Alt-Del */
void arch_idle(void);                  /* wait for an interrupt (hlt) */
void arch_kstack(void *top);           /* where a ring-3 trap lands (the TSS's esp0) */
int arch_user_entry(ULONG entry);      /* a process starting here runs in ring 3 */
/* Memory protection (B5e; arch/pc/mmu.c, no-ops hosted). Ring 3's access to
 * pages: 0 none, 1 read, 2 read and write; each page keeps a mode number. */
int arch_paging(void);
void arch_prot(ULONG a, ULONG len, int prot);
void arch_setmode(ULONG a, ULONG len, int mode);
int arch_getmode(ULONG a);
int arch_view(int all);         /* the page tables with every program's memory open, or the usual ones; 0: there is one set */
void arch_tlbflush(void);
void arch_code(const void *p, ULONG len);  /* new code written there (a loaded program): the instruction cache on ARM; nothing on x86 */
/* FPU and SSE registers, one copy per process (arch/pc/cpu.c; no-ops hosted).
 * Areas are ARCH_FPU_SIZE bytes, 16-aligned. */
#define ARCH_FPU_SIZE 512
void arch_fpu_init(void);               /* at boot: FPU (and SSE) on */
void arch_fpu_new(void *area);          /* a new process's clean state */
void arch_fpu_switch(void *save, const void *load);
/* Where the Atari's system variables (0x400-0x5FF) can be kept for programs
 * that read them directly in supervisor mode: true on the PC, where those
 * addresses are the real-mode BIOS data area the kernel no longer needs;
 * false hosted (Linux keeps address 0). */
bool arch_lowmem(void);
ULONG arch_irq_save(void);             /* interrupts off; returns the old state */
void arch_irq_restore(ULONG state);    /* as before arch_irq_save */

#endif
