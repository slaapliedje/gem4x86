/* GEMDOS entry and process switching on x86.
 *
 * Every process, and the kernel as the root process, keeps its context on
 * its own stack: four callee-saved registers on top of the frame that
 * returns to the caller (iret frame on the PC, a return address hosted).
 * The basepage holds the saved stack pointer at 0x7c (p_areg[4], where the
 * 68000 kept a7) and the return value at 0x68 (p_dreg[0], d0).
 *
 * A call saves the context into run's basepage, switches to the GEMDOS
 * stack and calls gd_dispatch(args). The return resumes whatever `run` is
 * then: the caller, the parent (Pterm) or a new child (Pexec). */

#define PD_D0   0x68
#define PD_CTX  0x7c

	.text
#ifndef HOSTED
/* PC: int 0x81 (a trap gate). From ring 0 the CPU pushed eflags, cs, eip
 * on the caller's stack, and the arguments start above the binding's
 * return address. From ring 3 (B5e) it switched to the process's trap
 * stack (the TSS's esp0) and pushed ss and esp too; the arguments are on
 * the program's stack, at that esp. The context saved is then
 *   ebx esi edi ebp | eip cs eflags esp ss
 * and gd_resume's iret goes back to ring 3. */
	.global gd_trap
gd_trap:
	push %ebp
	push %edi
	push %esi
	push %ebx
	testb $3, 20(%esp)          /* the caller's cs */
	jnz  1f
	lea  32(%esp), %ecx         /* 4 regs, iret frame, stub return -> fn */
	jmp  gd_enter
1:	mov  28(%esp), %ecx         /* the program's esp: stub return, then fn */
	add  $4, %ecx
	jmp  gd_enter
#else
/* Hosted: the kernel calls gemdos() directly ... */
	.global gemdos
gemdos:
	push %ebp
	push %edi
	push %esi
	push %ebx
	lea  20(%esp), %ecx         /* 4 regs, return -> fn */
	jmp  gd_enter
/* ... and a program's int 0x81 faults; hosted.c pushes the address after
 * the int instruction and sends it here, so one more return address. */
	.global gd_int81
gd_int81:
	push %ebp
	push %edi
	push %esi
	push %ebx
	lea  24(%esp), %ecx
	jmp  gd_enter
#endif

gd_enter:
	cmp  gd_kbase, %esp         /* GEMDOS is not reentrant */
	jb   1f
	cmp  gd_ktop, %esp
	jbe  gd_reentered
1:	mov  run, %eax
	mov  %esp, PD_CTX(%eax)
	mov  gd_ktop, %esp          /* this process's kernel stack (gemdos/proc.c) */
	sub  $12, %esp              /* 16-byte aligned at the call (i386 SysV) */
	push %ecx
	call gd_dispatch
	/* fall through: resume run with eax */
gd_resume:
	mov  run, %edx
	mov  PD_CTX(%edx), %esp
	pop  %ebx
	pop  %esi
	pop  %edi
	pop  %ebp
#ifndef HOSTED
	iret
#else
	ret
#endif

/* gouser(): resume run with the return value from its basepage (Pterm, Pexec) */
	.global gouser
gouser:
	mov  run, %edx
	mov  PD_D0(%edx), %eax
	jmp  gd_resume

gd_reentered:
	push $gd_reent_msg
	call kpanic

/* A program's _start returned: Pterm(eax). */
	.global prg_exit
prg_exit:
	push %eax
	push $0x4C
	call gemdos
	ud2

/* A signal handler returns here (gemdos/proc.c, proc_ret), its argument
 * on top and sigtramp's record above it: prev, mask, the call's return
 * value, the call's saved context. Psigreturn drops the record in the
 * kernel; then the call returns as it would have. */
	.global sigtramp
sigtramp:
	add  $4, %esp               /* the signal number */
	push $0x11A                 /* Psigreturn */
#ifndef HOSTED
	call 9f
#else
	call gemdos
#endif
	add  $4, %esp
	mov  8(%esp), %eax          /* the interrupted call's return value */
	mov  12(%esp), %esp         /* its context */
	pop  %ebx
	pop  %esi
	pop  %edi
	pop  %ebp
#ifndef HOSTED
	iret
9:	int  $0x81
	ret
#else
	ret
#endif

/* kerinfo's dos_tab and bios_tab (gemdos/ufs.c): one 10-byte thunk per
 * function, push n then jump, so a driver's (*dos_tab[n])(args) reaches
 * ufs_doscall(n, return, args...) as a plain C call. */
	.global dos_thunks, bios_thunks
dos_thunks:
	.set n, 0
	.rept 0x140
	.byte 0x68
	.long n
	.byte 0xe9
	.long dos_kcall - . - 4
	.set n, n + 1
	.endr
bios_thunks:
	.set n, 0
	.rept 12
	.byte 0x68
	.long n
	.byte 0xe9
	.long bios_kcall - . - 4
	.set n, n + 1
	.endr
dos_kcall:
	call ufs_doscall            /* (n, return, args...) */
	add  $4, %esp
	ret
bios_kcall:
	call ufs_bioscall
	add  $4, %esp
	ret

/* long gd_setjmp(long buf[6]); gd_longjmp(buf, rc): ebx esi edi ebp esp eip */
	.global gd_setjmp, gd_longjmp
gd_setjmp:
	mov  4(%esp), %eax
	mov  %ebx, 0(%eax)
	mov  %esi, 4(%eax)
	mov  %edi, 8(%eax)
	mov  %ebp, 12(%eax)
	lea  4(%esp), %ecx
	mov  %ecx, 16(%eax)
	mov  (%esp), %ecx
	mov  %ecx, 20(%eax)
	xor  %eax, %eax
	ret
gd_longjmp:
	mov  4(%esp), %edx
	mov  8(%esp), %eax
	test %eax, %eax
	jnz  1f
	inc  %eax
1:	mov  0(%edx), %ebx
	mov  4(%edx), %esi
	mov  8(%edx), %edi
	mov  12(%edx), %ebp
	mov  16(%edx), %esp
	jmp  *20(%edx)

/* void proc_switch(long *save, long next): keep this context's stack pointer
 * in *save and continue the one saved at next (gemdos/proc.c). */
	.global proc_switch
proc_switch:
	mov  4(%esp), %eax
	mov  8(%esp), %edx
	pushf
	push %ebp
	push %edi
	push %esi
	push %ebx
	mov  %esp, (%eax)
	mov  %edx, %esp
	pop  %ebx
	pop  %esi
	pop  %edi
	pop  %ebp
	popf
	ret

#ifndef HOSTED
/* proc_enter_user(sp, entry): the same in ring 3 (B5e). */
	.global proc_enter_user
proc_enter_user:
	mov  8(%esp), %edx
	mov  4(%esp), %ecx
	push $0x23                  /* ss */
	push %ecx                   /* esp */
	push $0x202                 /* eflags: interrupts on */
	push $0x1B                  /* cs */
	push %edx                   /* eip */
	xor  %eax, %eax
	xor  %ebx, %ebx
	xor  %ecx, %ecx
	xor  %edx, %edx
	xor  %esi, %esi
	xor  %edi, %edi
	xor  %ebp, %ebp
	iret

/* Code a ring-3 program runs of the kernel's: its own page, the only one
 * of the kernel's a program may execute once paging protects the rest. */
	.section .utext, "ax"
/* A program's _start returned: Pterm(eax). */
	.global prg_exit_user
prg_exit_user:
	push %eax
	push $0x4C
	push $0                     /* where the binding's return would be */
	int  $0x81
	ud2

/* A ring-3 handler returns here (proc_ret): sig on top, the record right
 * above it. Psigreturn sees the record at its caller's esp + 8 and puts
 * the interrupted call's context back, so the call returns from here. */
	.global sigtramp_user
sigtramp_user:
	add  $4, %esp
	push $0x11A                 /* Psigreturn */
	push $0
	int  $0x81
	ud2
	.text
#endif

/* proc_enter(sp, entry): start a new process's program on its own stack. */
	.global proc_enter
proc_enter:
	mov  8(%esp), %edx
	mov  4(%esp), %esp
	xor  %eax, %eax
	xor  %ebx, %ebx
	xor  %ecx, %ecx
	xor  %esi, %esi
	xor  %edi, %edi
	xor  %ebp, %ebp
	jmp  *%edx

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
#ifdef HOSTED
	.section .note.GNU-stack,"",@progbits
#endif
