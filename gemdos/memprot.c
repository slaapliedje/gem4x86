/* MiNT's memory protection (B5e), as memprot.c did with the 68030's MMU:
 * which of GEMDOS's memory a program in ring 3 may use. Compiled with
 * bdos/fs.h, as gemdos/proc.c is.
 *
 * Every block GEMDOS hands out is whole pages (mem.c's QUANTUM) and has a
 * mode, kept per page by the back end (arch/pc/mmu.c):
 *   private   only its owner                        MX_PRIVATE   1
 *   global    everybody, read and write             MX_GLOBAL    2
 *   super     only its owner (and ring 0)           MX_SUPER     3
 *   readable  everybody reads, its owner writes     MX_READABLE  4
 * A block takes the mode Mxalloc asks for (bits 4-7 of its mode, as MiNT
 * reads them), or else its owner's: the program header's bits 4-5
 * (PF_PRIVATE ...), and global for the AES's own processes and the
 * kernel, whose blocks (resources, menus, PDs) programs are handed.
 *
 * A program also uses its parent's blocks when it runs in them (Pexec 4,
 * 104: its basepage is the parent's). Free memory is nobody's. Ring 0 (the
 * kernel, the AES, the desktop, accessories, a program after Super) is
 * never stopped.
 *
 * The page tables hold one program's view at a time: mp_sync() sets it
 * up before a return to ring 3, when the blocks changed or another
 * program runs. */
#include "fs.h"
#include "proc.h"

unsigned long arch_irq_save(void);      /* arch: interrupts off */

extern int arch_paging(void);
extern void arch_prot(unsigned long a, unsigned long len, int prot);
extern void arch_setmode(unsigned long a, unsigned long len, int mode);
extern int arch_getmode(unsigned long a);
extern void arch_tlbflush(void);
extern int arch_view(int all);          /* the page tables with all programs open; 0: there are none */

enum { MX_HEADER, MX_PRIVATE, MX_GLOBAL, MX_SUPER, MX_READABLE };
enum { NONE, READ, WRITE };

static int dirty = 1;
static struct proc *mapped;             /* whose view the tables hold */

/* What is open to ring 3 now, to close it again. */
#define NOPEN 64
static struct { ulong a, len; } opened[NOPEN];
static int nopen, overflow;

void mp_dirty(void) { dirty = 1; }

/* Ptermres takes a program's blocks out of GEMDOS's lists (xmunhook), but
 * what is global stays open: a GDOS hands out addresses in its memory. */
#define NRES 32
static struct { ulong a, len; int prot; } res[NRES];
static int nres;

/* mem.c: a new block; its mode is its owner's until Mxalloc says. */
void x86_memnew(void *start, unsigned long len)
{
	arch_setmode((ulong)start, len, MX_HEADER);
	dirty = 1;
}

/* Mxalloc's mode word: bits 4-7, 0 for the owner's. */
void mp_xalloc(long block, ulong len, int mode)
{
	int m = (mode >> 4) & 15;
	if (block > 0 && m >= MX_PRIVATE && m <= MX_READABLE)
		arch_setmode((ulong)block, (len + 4095) & ~4095UL, m);
}

static struct proc *proc_of(PD *pd)
{
	for (struct proc *p = procs; p < &procs[NPROC]; p++)
		if (p->state != P_FREE && p->state != P_ZOMBIE && p->pd == pd)
			return p;
	return 0;
}

static int mode_of(MD *m)
{
	int mode = arch_getmode((ulong)m->m_start);
	if (mode != MX_HEADER)
		return mode;
	struct proc *o = proc_of(m->m_own);
	if (o)
		return o->user ? (int)((o->pd->p_hflags >> 4) & 3) + 1 : MX_GLOBAL;
	/* Loaded, not started yet (Pexec 3): its header says. */
	return (int)((m->m_own->p_hflags >> 4) & 3) + 1;
}

static int access_of(struct proc *p, MD *m)
{
	if (m->m_own == p->pd || (p->share && m->m_own == p->share))
		return WRITE;
	switch (mode_of(m)) {
	case MX_GLOBAL:   return WRITE;
	case MX_READABLE: return READ;
	default:          return NONE;
	}
}

static void close_all(void)
{
	if (overflow) {
		for (MD *m = pmd.mp_mal; m; m = m->m_link)
			arch_prot((ulong)m->m_start, m->m_length, NONE);
		for (MD *m = pmd.mp_mfl; m; m = m->m_link)
			arch_prot((ulong)m->m_start, m->m_length, NONE);
	} else {
		for (int i = 0; i < nopen; i++)
			arch_prot(opened[i].a, opened[i].len, NONE);
	}
	nopen = 0;
	overflow = 0;
}

/* The running program is about to stay resident with `keep' bytes from its
 * basepage on. */
void mp_resident(ulong keep)
{
	struct proc *p = curproc;
	for (MD *m = pmd.mp_mal; m; m = m->m_link) {
		if (m->m_own != p->pd || nres == NRES)
			continue;
		int mode = mode_of(m);
		if (mode != MX_GLOBAL && mode != MX_READABLE)
			continue;
		ulong len = m->m_length;
		if ((ulong)m->m_start == (ulong)p->pd && ((keep + 4095) & ~4095UL) < len)
			len = (keep + 4095) & ~4095UL;
		res[nres].a = (ulong)m->m_start;
		res[nres].len = len;
		res[nres++].prot = mode == MX_GLOBAL ? WRITE : READ;
	}
	dirty = 1;
}

_Bool mp_owns(ulong a, ulong n);
_Bool mp_owned(struct proc *p, ulong a, ulong n);
_Bool mp_owned(struct proc *p, ulong a, ulong n)
{
	for (MD *m = pmd.mp_mal; m; m = m->m_link)
		if (m->m_own == p->pd && a >= (ulong)m->m_start && n <= m->m_length && a - (ulong)m->m_start <= m->m_length - n)
			return 1;
	return 0;
}
_Bool mp_owns(ulong a, ulong n)          /* the running program's own memory */
{
	return mp_owned(curproc, a, n);
}

/* Just before a return to ring 3 (gemdos/glue.c, arch/pc/cpu.c). Leaves
 * interrupts off. */
void mp_sync(void)
{
	static int all, slow;                   /* the open tables are in use; or, without them, everything opened here */
	struct proc *p = curproc;
	if (!p || !p->user || !arch_paging())
		return;
	/* Off until the iret to ring 3 brings the program's flags back: were
	 * another process to run in between, this one would go on with that
	 * one's view of memory (the timer syncs only when it interrupted ring 3). */
	(void)arch_irq_save();
	int want = p->aesopen || p->aesdepth;
	if (want != all && arch_view(want))
		all = want;
	if (all)
		return;
	if (want != slow)
		dirty = 1;
	slow = want;
	if (!dirty && mapped == p)
		return;
	close_all();
	for (MD *m = pmd.mp_mal; m; m = m->m_link) {
		int a = want ? WRITE : access_of(p, m);
		if (a == NONE)
			continue;
		arch_prot((ulong)m->m_start, m->m_length, a);
		if (nopen < NOPEN) {
			opened[nopen].a = (ulong)m->m_start;
			opened[nopen].len = m->m_length;
			nopen++;
		} else {
			overflow = 1;
		}
	}
	for (int i = 0; i < nres; i++)
		arch_prot(res[i].a, res[i].len, res[i].prot);
	arch_tlbflush();
	mapped = p;
	dirty = 0;
}
