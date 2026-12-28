#ifndef PC_CPU_H
#define PC_CPU_H

#include <tos/types.h>

#ifdef __x86_64__
/* Matches the push order in isr64.S. Long mode always pushes ss and rsp. */
struct regs {
	uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
	uint64_t rdi, rsi, rbp, rbx, rdx, rcx, rax;
	uint64_t vec, err;
	uint64_t rip, cs, rflags, rsp, ss;
};
#define R_IP(r)  ((ULONG)(r)->rip)
#define R_PC(r)  ((r)->rip)             /* to change it */
#define R_SP(r)  ((ULONG)(r)->rsp)      /* ring 3's */
#define R_CS(r)  ((ULONG)(r)->cs)
#define R_VEC(r) ((ULONG)(r)->vec)
#define R_RET(r) ((r)->rax)
#else
/* Matches the push order in isr.S. */
struct regs {
	ULONG gs, fs, es, ds;
	ULONG edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
	ULONG vec, err;
	ULONG eip, cs, eflags;
	ULONG useresp, ss;          /* only when the trap came from ring 3 */
};
#define R_IP(r)  ((r)->eip)
#define R_PC(r)  ((r)->eip)
#define R_SP(r)  ((r)->useresp)
#define R_CS(r)  ((r)->cs)
#define R_VEC(r) ((r)->vec)
#define R_RET(r) ((r)->eax)
#endif

void cpu_init(void);            /* GDT, IDT, PIC, PIT */
void cpu_irq_on(void);
extern void (*pc_irq_handler[16])(void);
void pc_irq_unmask(int irq);

#endif
