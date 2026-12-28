/* GEMDOS entry and process switching in long mode (gate.S for i386).
 *
 * The model is gate.S's: every process keeps its context on its own stack,
 * the basepage holds the saved stack pointer at 0x7c (p_areg[4]) and the
 * return value at 0x68 (p_dreg[0]). Stacks are below 4 GB (x32), so 32 bits
 * of a stack pointer are all of it.
 *
 * int 0x81 always pushes ss, rsp, rflags, cs, rip in long mode, from ring 0
 * as from ring 3 (the program's trap stack, the TSS's rsp0). The context
 * saved is the callee-saved registers on top of that frame:
 *   rbx rbp r12 r13 r14 r15 | rip cs rflags rsp ss      (8 bytes each)
 * The x32 binding (gemdos(fn, ...): int 0x81; ret) has the function number
 * and the first five arguments in rdi, rsi, rdx, rcx, r8, r9 and the rest on
 * the caller's stack above its return address. gd_trap lays them out as the
 * array of longs gd_dispatch takes, as the i386 stack had them. */

#define PD_D0   0x68
#define PD_CTX  0x7c
#define NARGS   16                  /* the function number and 15 arguments */

	.text
	.global gd_trap
gd_trap:
	push %r15
	push %r14
	push %r13
	push %r12
	push %rbp
	push %rbx
	mov  gd_kbase(%rip), %eax   /* GEMDOS is not reentrant */
	cmp  %rax, %rsp
	jb   1f
	mov  gd_ktop(%rip), %eax
	cmp  %rax, %rsp
	jbe  gd_reentered
1:	mov  run(%rip), %eax
	mov  %esp, PD_CTX(%rax)
	mov  %rsp, %r11             /* the context */
	mov  gd_ktop(%rip), %eax    /* this process's kernel stack (gemdos/proc.c) */
	mov  %rax, %rsp
	sub  $4 * NARGS, %rsp       /* long args[NARGS], 16-byte aligned */
	mov  %edi, 0(%rsp)
	mov  %esi, 4(%rsp)
	mov  %edx, 8(%rsp)
	mov  %ecx, 12(%rsp)
	mov  %r8d, 16(%rsp)
	mov  %r9d, 20(%rsp)
	mov  72(%r11), %rax         /* the caller's rsp: the binding's return address */
	.set i, 0
	.rept NARGS - 6
	mov  8 + 8 * i(%rax), %ecx
	mov  %ecx, 24 + 4 * i(%rsp)
	.set i, i + 1
	.endr
	mov  %rsp, %rdi
	call gd_dispatch
	/* fall through: resume run with eax */
gd_resume:
	mov  run(%rip), %edx
	mov  PD_CTX(%rdx), %esp
	pop  %rbx
	pop  %rbp
	pop  %r12
	pop  %r13
	pop  %r14
	pop  %r15
	iretq

/* gouser(): resume run with the return value from its basepage (Pterm, Pexec) */
	.global gouser
gouser:
	mov  run(%rip), %edx
	mov  PD_D0(%rdx), %eax
	jmp  gd_resume

gd_reentered:
	lea  gd_reent_msg(%rip), %rdi
	xor  %eax, %eax
	call kpanic

/* A ring-0 program's _start returned: Pterm(eax). */
	.global prg_exit
prg_exit:
	mov  %eax, %esi
	mov  $0x4C, %edi
	call gemdos
	ud2

/* kerinfo's dos_tab and bios_tab (gemdos/ufs.c): one 12-byte thunk per
 * function. A driver's (*dos_tab[n])(a1, ..., a5) has its arguments in rdi
 * to r8; the thunk adds n as the sixth, r9, and jumps to ufs_doscall64. */
	.global dos_thunks, bios_thunks
dos_thunks:
	.set n, 0
	.rept 0x140
	.byte 0x41, 0xb9            /* mov $n, %r9d */
	.long n
	.byte 0xe9                  /* jmp */
	.long ufs_doscall64 - . - 4
	.byte 0x90
	.set n, n + 1
	.endr
bios_thunks:
	.set n, 0
	.rept 12
	.byte 0x41, 0xb9
	.long n
	.byte 0xe9
	.long ufs_bioscall64 - . - 4
	.byte 0x90
	.set n, n + 1
	.endr

/* long gd_setjmp(long buf[14]); gd_longjmp(buf, rc):
 * rbx rbp r12 r13 r14 r15 (8 bytes each), esp, eip */
	.global gd_setjmp, gd_longjmp
gd_setjmp:
	mov  %rbx, 0(%rdi)
	mov  %rbp, 8(%rdi)
	mov  %r12, 16(%rdi)
	mov  %r13, 24(%rdi)
	mov  %r14, 32(%rdi)
	mov  %r15, 40(%rdi)
	lea  8(%rsp), %rax
	mov  %eax, 48(%rdi)
	mov  (%rsp), %rax
	mov  %eax, 52(%rdi)
	xor  %eax, %eax
	ret
gd_longjmp:
	mov  %esi, %eax
	test %eax, %eax
	jnz  1f
	inc  %eax
1:	mov  0(%rdi), %rbx
	mov  8(%rdi), %rbp
	mov  16(%rdi), %r12
	mov  24(%rdi), %r13
	mov  32(%rdi), %r14
	mov  40(%rdi), %r15
	mov  48(%rdi), %esp
	mov  52(%rdi), %ecx
	jmp  *%rcx

/* void proc_switch(long *save, long next): keep this context's stack pointer
 * in *save and continue the one saved at next (gemdos/proc.c). The frame:
 *   r15 r14 r13 r12 rbx rbp rflags | return address */
	.global proc_switch
proc_switch:
	pushfq
	push %rbp
	push %rbx
	push %r12
	push %r13
	push %r14
	push %r15
	mov  %esp, (%rdi)
	mov  %esi, %esp
	pop  %r15
	pop  %r14
	pop  %r13
	pop  %r12
	pop  %rbx
	pop  %rbp
	popfq
	ret

/* proc_enter(sp, entry, arg): start a new process's program on its own
 * stack, as the call entry(arg) that returns to what sp points at. */
	.global proc_enter
proc_enter:
	mov  %edi, %esp
	mov  %esi, %eax
	mov  %edx, %edi
	xor  %ebx, %ebx
	xor  %ecx, %ecx
	xor  %edx, %edx
	xor  %esi, %esi
	xor  %ebp, %ebp
	xor  %r8d, %r8d
	xor  %r9d, %r9d
	xor  %r10d, %r10d
	xor  %r11d, %r11d
	xor  %r12d, %r12d
	xor  %r13d, %r13d
	xor  %r14d, %r14d
	xor  %r15d, %r15d
	jmp  *%rax

/* proc_enter_user(sp, entry, arg): the same in ring 3 (B5e). */
	.global proc_enter_user
proc_enter_user:
	mov  %edi, %edi
	push $0x23                  /* ss */
	push %rdi                   /* rsp */
	push $0x202                 /* rflags: interrupts on */
	push $0x1B                  /* cs */
	mov  %esi, %esi
	push %rsi                   /* rip */
	mov  %edx, %edi
	xor  %eax, %eax
	xor  %ebx, %ebx
	xor  %ecx, %ecx
	xor  %edx, %edx
	xor  %esi, %esi
	xor  %ebp, %ebp
	xor  %r8d, %r8d
	xor  %r9d, %r9d
	xor  %r10d, %r10d
	xor  %r11d, %r11d
	xor  %r12d, %r12d
	xor  %r13d, %r13d
	xor  %r14d, %r14d
	xor  %r15d, %r15d
	iretq

/* Code a ring-3 program runs of the kernel's: its own page, the only one
 * of the kernel's a program may execute once paging protects the rest. */
	.section .utext, "ax"
/* A ring-3 program's _start returned: Pterm(eax). */
	.global prg_exit_user
prg_exit_user:
	mov  %eax, %esi
	mov  $0x4C, %edi
	int  $0x81
	ud2

/* A signal handler runs from here, in either ring (proc_ret): the call
 * resumes at sigcall_user with the handler and the signal on its stack and
 * the record right above them. The handler's return leaves rsp at the
 * record; Psigreturn finds it at the rsp of this int and puts the
 * interrupted call's context back, so the call returns from here. */
	.global sigcall_user, sigtramp_user
sigcall_user:
	pop  %rax                   /* the handler */
	pop  %rdi                   /* handler(sig) */
	call *%rax
sigtramp_user:
	mov  $0x11A, %edi           /* Psigreturn */
	int  $0x81
	ud2
	.text

/* Where an AES call made in the caller's process returns to (cpu.c): this
 * trap ends the call, and the kernel knows where it came from. */
	.section .utext, "ax"
	.global aes_back, aes_back_end
aes_back:
	int  $0x82
aes_back_end:
	ud2

	.section .rodata
gd_reent_msg:
	.asciz "GEMDOS called from inside GEMDOS"

	.data
	.global gd_kbase, gd_ktop
gd_kbase: .long gd_stack       /* the running process's kernel stack */
gd_ktop:  .long gd_stack_top

	.bss
	.align 16
	.global gd_stack, gd_stack_top
gd_stack:
	.space 16384
gd_stack_top:
