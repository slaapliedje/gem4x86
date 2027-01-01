/* Paging for MiNT's memory protection (B5e).
 *
 * One page table set maps all RAM 1:1 (and the framebuffer), so the kernel
 * sees memory as it did without paging. Only the user bit differs: ring 0
 * reaches every page (CR0.WP stays 0, so read-only pages are read-only to
 * ring 3 alone), and ring 3 only the pages gemdos/memprot.c opens to the
 * running program. Everything starts closed but the page with the code
 * programs run of the kernel's (.utext) and the framebuffer.
 *
 * Each page's protection mode (MiNT's private, global, super, readable)
 * is kept in its entry's three free bits, so the allocator needs no table
 * of its own. The tables come off the top of RAM, before GEMDOS sees it.
 *
 * Long mode (x32) has the same scheme with 8-byte entries and two levels
 * more: one PML4 entry, four PDPT entries and four page directories cover
 * the low 4 GB, so the directories read as one array of 2048 entries of
 * 2 MB each. Paging cannot be off there: "nomemprot" opens every page. */
#include <tos/types.h>
#include <tos/arch.h>
#include <tos/fb.h>
#include <tos/panic.h>
#include <tos/kprintf.h>

#ifdef __x86_64__
typedef uint64_t pte_t;
#define PT_SHIFT 21                     /* one page table maps 2 MB */
#define PT_N     512
#define NDIR     2048                   /* directory entries for 4 GB */
#else
typedef ULONG pte_t;
#define PT_SHIFT 22                     /* one page table maps 4 MB */
#define PT_N     1024
#define NDIR     1024
#endif
#define PAGE  4096UL
#define PT_P  0x001UL
#define PT_RW 0x002UL
#define PT_U  0x004UL
#define PT_NOCACHE 0x018UL              /* PCD, PWT */
#define IO_TABLES 56                    /* page tables for devices (mmu_map_io) */
#define PT_MODE_SHIFT 9                 /* bits 9-11: free for the OS */
#define PT_MODE (7UL << PT_MODE_SHIFT)
#define PT_ADDR(e) ((uintptr_t)((e) & ~(pte_t)(PAGE - 1)))

static pte_t *pdir;
static pte_t *tpool, *tpool_end;        /* page tables not used yet */
static bool paging;                     /* memory protection is on */
static ULONG ram_end, vwin_end;         /* where RAM ends; the window's end (tos/vm86.h), 0: there is none */
#ifndef __x86_64__
static pte_t *odir;                     /* the open view (mmu_open_init); NULL: none */
#endif

extern char __utext_start[], __utext_end[];

static pte_t *entry(ULONG a)
{
	pte_t *pde = &pdir[a >> PT_SHIFT];
	if (!(*pde & PT_P)) {
		if (tpool >= tpool_end)
			kpanic("mmu: out of page tables mapping %08lx", a);
		pte_t *t = tpool;
		tpool += PT_N;
		for (int i = 0; i < PT_N; i++)
			t[i] = 0;
		/* The directory lets everything through; the page decides. */
		*pde = (pte_t)(uintptr_t)t | PT_P | PT_RW | PT_U;
#ifndef __x86_64__
		if (odir)
			odir[a >> PT_SHIFT] = *pde;
#endif
	}
	return (pte_t *)PT_ADDR(*pde) + ((a >> 12) & (PT_N - 1));
}

static pte_t *lookup(ULONG a)
{
	pte_t pde = pdir[a >> PT_SHIFT];
	if (!(pde & PT_P))
		return NULL;
	pte_t *e = (pte_t *)PT_ADDR(pde) + ((a >> 12) & (PT_N - 1));
	return (*e & PT_P) ? e : NULL;
}

static void map(ULONG a, ULONG len, ULONG flags)
{
	for (ULONG p = a & ~(PAGE - 1); p < a + len; p += PAGE) {
		pte_t *e = entry(p);
		*e = p | flags | (*e & PT_MODE);
		if (p + PAGE < p)
			break;
	}
}

#ifndef __x86_64__
ULONG *mmu_dir(void);                   /* for arch/pc/v86.c; NULL without paging */
ULONG *mmu_dir(void) { return paging ? pdir : NULL; }
#endif

bool mmu_there(ULONG a);
bool mmu_there(ULONG a) { return !pdir || lookup(a); }

void arch_tlbflush(void);

/* A device's registers: ring 0 only, not cached. What is mapped already
 * (RAM, the screen) stays as it is. NULL if the page tables run out. */
volatile void *mmu_map_io(ULONG a, ULONG len);
volatile void *mmu_map_io(ULONG a, ULONG len)
{
	if (pdir)
		for (ULONG p = a & ~(PAGE - 1); p < a + len; p += PAGE) {
			if (!(pdir[p >> PT_SHIFT] & PT_P) && tpool >= tpool_end)
				return NULL;
			pte_t *e = entry(p);
			if (!(*e & PT_P)) {
				*e = p | PT_P | PT_RW | PT_NOCACHE;
				arch_tlbflush();
			}
			if (p + PAGE < p)
				break;
		}
	return (volatile void *)(uintptr_t)a;
}

/* The x86 keeps its instruction cache in step with writes itself. */
void arch_code(const void *p, ULONG len) { (void)p; (void)len; }

void arch_tlbflush(void)
{
	if (!paging)
		return;
#ifdef __x86_64__
	__asm__ volatile("mov %%cr3, %%rax\n\tmov %%rax, %%cr3" : : : "rax", "memory");
#else
	__asm__ volatile("mov %%cr3, %%eax\n\tmov %%eax, %%cr3" : : : "eax", "memory");
#endif
}

/* More of the graphics card's memory, open to programs as the display is. */
bool mmu_map_screen(ULONG a, ULONG len);
bool mmu_map_screen(ULONG a, ULONG len)
{
	if (!pdir)
		return false;                   /* no paging: it is all there */
	ULONG span = 1UL << PT_SHIFT;
	if ((ULONG)(tpool_end - tpool) < (len / span + 2) * PT_N)
		return false;
	map(a, len, PT_P | PT_RW | PT_U);
	arch_tlbflush();
	return true;
}

/* PAT entry 1 (the PWT bit alone), which wc.c made write combining, for the
 * screen's pages. False without paging. */
bool mmu_combine(ULONG a, ULONG len);
bool mmu_combine(ULONG a, ULONG len)
{
	if (!pdir)
		return false;
	for (ULONG p = a & ~(PAGE - 1); p < a + len; p += PAGE) {
		pte_t *e = lookup(p);
		if (e)
			*e = (*e & ~(pte_t)PT_NOCACHE) | 0x008UL;
	}
#ifdef __x86_64__
	__asm__ volatile("mov %%cr3, %%rax\n\tmov %%rax, %%cr3" : : : "rax", "memory");
#else
	__asm__ volatile("mov %%cr3, %%eax\n\tmov %%eax, %%cr3" : : : "eax", "memory");
#endif
	return true;
}

/* What ring 3 may do with the pages of [a, a+len): 0 nothing, 1 read,
 * 2 read and write. Takes effect at arch_tlbflush. */
void arch_prot(ULONG a, ULONG len, int prot)
{
	if (!paging)
		return;
	for (ULONG p = a & ~(PAGE - 1); p < a + len; p += PAGE) {
		pte_t *e = lookup(p);
		if (!e)
			continue;
		pte_t v = (*e & ~(pte_t)(PT_U | PT_RW)) | PT_RW;
		if (prot == 1)
			v = (v & ~(pte_t)PT_RW) | PT_U;
		else if (prot == 2)
			v |= PT_U;
		*e = v;
	}
}

void arch_setmode(ULONG a, ULONG len, int mode)
{
	if (!paging)
		return;
	for (ULONG p = a & ~(PAGE - 1); p < a + len; p += PAGE) {
		pte_t *e = lookup(p);
		if (e)
			*e = (*e & ~(pte_t)PT_MODE) | ((pte_t)mode << PT_MODE_SHIFT & PT_MODE);
	}
}

int arch_getmode(ULONG a)
{
	pte_t *e = paging ? lookup(a) : NULL;
	return e ? (int)((*e & PT_MODE) >> PT_MODE_SHIFT) : 0;
}

int arch_paging(void) { return paging; }

/* The open view, for an AES that runs in its callers' processes (XGEM): a
 * second directory whose tables for the RAM have all of [bot, top), GEMDOS's
 * memory, open to ring 3; the kernel's stays closed, and the tables beyond the
 * RAM (the screen, devices) are the same ones. It never changes, so going
 * from one view to the other is a load of CR3. */
#ifndef __x86_64__
static ULONG open_top;                  /* RAM's end when it was made room for */

void mmu_open_init(ULONG bot, ULONG top);
void mmu_open_init(ULONG bot, ULONG top)
{
	if (!paging || !open_top)
		return;
	pte_t *dir = tpool;
	tpool += PT_N;
	for (int i = 0; i < NDIR; i++)
		dir[i] = pdir[i];
	for (ULONG a = 0; a < open_top; a += 1UL << PT_SHIFT) {
		const pte_t *from = (const pte_t *)PT_ADDR(pdir[a >> PT_SHIFT]);
		pte_t *t = tpool;
		tpool += PT_N;
		for (ULONG i = 0; i < PT_N; i++) {
			ULONG p = a + i * PAGE;
			t[i] = from[i] | (p >= bot && p < top ? PT_U | PT_RW : 0);
		}
		dir[a >> PT_SHIFT] = (pte_t)(uintptr_t)t | PT_P | PT_RW | PT_U;
	}
	odir = dir;
	kprintf("memory protection: open view for the AES at %08lx\n", (ULONG)(uintptr_t)odir);
}

int arch_view(int all)
{
	if (!paging || !odir)
		return 0;
	__asm__ volatile("mov %0, %%cr3" : : "r"(all ? odir : pdir) : "memory");
	return 1;
}
#else
int arch_view(int all) { (void)all; return 0; }
#endif

/* Memory at a second address, for the running program alone (X_VMAP): in the
 * window at 4 MB, which TOS leaves free, or above the RAM. gemdos/proc.c sets
 * them when another program runs, before anything of its memory is touched. */
struct vmap { unsigned long v, p, n; };
static struct vmap vmaps[8];
static int nvmaps;

void mmu_window(ULONG end);
void mmu_window(ULONG end) { vwin_end = paging ? end : 0; }

static void vpage(ULONG v, pte_t to)
{
	if (v < ram_end && !(v >= 0x400000 && v < vwin_end)) {  /* the RAM's (X_VMEMS): only the place changes, not who may */
		pte_t *e = entry(v);
		*e = (*e & (PAGE - 1)) | (to & ~(pte_t)(PAGE - 1));
#ifndef __x86_64__
		if (odir && PT_ADDR(odir[v >> PT_SHIFT]) != PT_ADDR(pdir[v >> PT_SHIFT])) {
			e = (pte_t *)PT_ADDR(odir[v >> PT_SHIFT]) + (v >> 12 & (PT_N - 1));
			*e = (*e & (PAGE - 1)) | (to & ~(pte_t)(PAGE - 1));
		}
#endif
		return;
	}
	*entry(v) = to;
#ifndef __x86_64__
	if (odir && PT_ADDR(odir[v >> PT_SHIFT]) != PT_ADDR(pdir[v >> PT_SHIFT]))
		((pte_t *)PT_ADDR(odir[v >> PT_SHIFT]))[v >> 12 & (PT_N - 1)] = to;
#endif
}

bool arch_in_window(unsigned long v);
bool arch_in_window(unsigned long v) { return v >= 0x400000 && v < vwin_end; }
bool arch_vmap_ok(unsigned long v, unsigned long n);
bool arch_vmap_ok(unsigned long v, unsigned long n)
{
	if (!paging)
		return false;
	if (v >= 0x400000 && v + n <= vwin_end)
		return true;
	if (v < ((ram_end + 0xFFFF) & ~0xFFFFUL) || v + n > 0x80000000UL)
		return false;
	ULONG t = 0;                            /* new tables */
	for (ULONG a = v & ~((1UL << PT_SHIFT) - 1); a < v + n; a += 1UL << PT_SHIFT)
		t += !(pdir[a >> PT_SHIFT] & PT_P);
	if ((ULONG)(tpool_end - tpool) < t * PT_N)
		return false;
	for (ULONG a = v; a < v + n; a += PAGE)
		if (lookup(a))                  /* a device's */
			return false;
	return true;
}

void arch_vmaps(const struct vmap *m, int n);
void arch_vmaps(const struct vmap *m, int n)
{
	for (int i = 0; i < nvmaps; i++)
		for (ULONG a = 0; a < vmaps[i].n; a += PAGE) {
			ULONG v = vmaps[i].v + a;
			vpage(v, v < vwin_end || v < ram_end ? v | PT_P | PT_RW : 0);
		}
	for (int i = 0; i < n; i++) {
		vmaps[i] = m[i];
		for (ULONG a = 0; a < m[i].n; a += PAGE)
			vpage(m[i].v + a, (m[i].p + a) | PT_P | PT_RW | PT_U);
	}
	nvmaps = n;
	arch_tlbflush();
}

/* Not where a device would look for it (DMA takes addresses for memory's) */
bool arch_moved(const void *b, ULONG n);
bool arch_moved(const void *b, ULONG n)
{
	ULONG a = (ULONG)(uintptr_t)b;
	for (int i = 0; i < nvmaps; i++)
		if (vmaps[i].v != vmaps[i].p && a < vmaps[i].v + vmaps[i].n && vmaps[i].v < a + n)
			return true;
	return false;
}

/* From arch_memory: RAM ends at *top. Take the tables from there, map, and
 * turn paging on. Boot word "nomemprot" leaves it off: no protection (in
 * long mode, which pages anyway: every page open to ring 3). */
void mmu_init(ULONG *top)
{
	bool prot = !cmdline_has("nomemprot");
#ifndef __x86_64__
	if (!prot)
		return;
#endif
	ULONG ram = *top;
	ram_end = ram;
	ULONG fbsize = fb.base ? (ULONG)fb.pitch * (ULONG)fb.height : 0;
	ULONG span = 1UL << PT_SHIFT;
	ULONG tables = (ram + span - 1) / span +
	               (fbsize ? (fbsize + 2 * span - 1) / span : 0) + IO_TABLES;
#ifndef __x86_64__
	if (cmdline_has("xgem")) {              /* and the open view's */
		tables += (ram + span - 1) / span + 1;
		open_top = ram;
	}
#endif
#ifdef __x86_64__
	ULONG need = (tables + 2 + NDIR / PT_N) * PAGE;    /* and PML4, PDPT, directories */
#else
	ULONG need = (tables + 1) * PAGE;       /* and the directory */
#endif
	*top = (ram - need) & ~(PAGE - 1);
	pte_t *base = (pte_t *)(uintptr_t)*top;
	for (ULONG i = 0; i < need / sizeof *base; i++)
		base[i] = 0;
#ifdef __x86_64__
	pte_t *pml4 = base, *pdpt = base + PT_N;
	pdir = pdpt + PT_N;
	pml4[0] = (pte_t)(uintptr_t)pdpt | PT_P | PT_RW | PT_U;
	for (int i = 0; i < NDIR / PT_N; i++)
		pdpt[i] = (pte_t)(uintptr_t)(pdir + i * PT_N) | PT_P | PT_RW | PT_U;
#else
	pdir = base;
#endif
	tpool = pdir + NDIR;
	tpool_end = (pte_t *)(uintptr_t)ram;

	ULONG ram_flags = prot ? PT_P | PT_RW : PT_P | PT_RW | PT_U;
	map(0, ram, ram_flags);                 /* RAM: the kernel's only */
	map((ULONG)(uintptr_t)__utext_start,
	    (ULONG)(uintptr_t)(__utext_end - __utext_start), prot ? PT_P | PT_U : ram_flags);
	if (fbsize)                             /* the screen: everybody's, as on the Atari */
		map((ULONG)(uintptr_t)fb.base, fbsize, PT_P | PT_RW | PT_U);

#ifdef __x86_64__
	__asm__ volatile("mov %0, %%cr3" : : "r"((uint64_t)(uintptr_t)pml4) : "memory");
	paging = prot;
	kprintf("long mode: %lu page tables at %08lx, memory protection %s\n",
		tables, (ULONG)(uintptr_t)base, prot ? "on" : "off");
	return;
#else
	__asm__ volatile(
		"mov %0, %%cr3\n\t"
		"mov %%cr0, %%eax\n\t"
		"or  $0x80000000, %%eax\n\t"
		"mov %%eax, %%cr0\n\t"
		"jmp 1f\n"
		"1:"
		: : "r"(pdir) : "eax", "memory");
	paging = true;
	kprintf("memory protection: paging on, %lu page tables at %08lx\n",
		tables, (ULONG)(uintptr_t)pdir);
#endif
}
