/* GEMDOS's memory: Malloc, Mfree, Mshrink. Blocks are whole pages, for the memory protection (gemdos/memprot.c). A
 * request takes the smallest free block it fits in, so that the largest, which Pexec gives to programs, stays. */
#include "fs.h"

#define PAGE 4096
#define NMD  4096

MPB pmd;
static MD mds[NMD], *spare;

void x86_memnew(void *start, unsigned long len);        /* gemdos/memprot.c */

static MD *md_new(char *start, long len, PD *owner, MD *next)
{
	MD *m = spare;
	if (m) {
		spare = m->m_link;
		*m = (MD){ next, start, len, owner };
	}
	return m;
}

static void md_gone(MD *m) { m->m_link = spare; spare = m; }

/* A block is free again: into the list by its address, one with its neighbours. */
static void give(MD *m)
{
	MD **q = &pmd.mp_mfl, *before = 0;
	while (*q && (*q)->m_start < m->m_start) {
		before = *q;
		q = &before->m_link;
	}
	m->m_own = 0;
	m->m_link = *q;
	*q = m;
	if (m->m_link && m->m_start + m->m_length == m->m_link->m_start) {
		MD *n = m->m_link;
		m->m_length += n->m_length;
		m->m_link = n->m_link;
		md_gone(n);
	}
	if (before && before->m_start + before->m_length == m->m_start) {
		before->m_length += m->m_length;
		before->m_link = m->m_link;
		md_gone(m);
	}
}

void gd_meminit(void)
{
	for (int i = 0; i < NMD; i++)
		md_gone(&mds[i]);
	MPB b;
	bios(0L, &b);                           /* Getmpb */
	pmd.mp_mfl = pmd.mp_mal = pmd.mp_rover = 0;
	for (MD *m = b.mp_mfl; m; m = m->m_link) {
		ulong a = ((ulong)m->m_start + PAGE - 1) & ~(PAGE - 1UL), e = ((ulong)m->m_start + (ulong)m->m_length) & ~(PAGE - 1UL);
		if (e > a)
			give(md_new((char *)a, (long)(e - a), 0, 0));
	}
}

long xmalloc(long n)
{
	MD **best = 0;
	long most = 0;
	if (n != -1) {
		if (n <= 0 || n > 0x7FFFFFFF - PAGE)
			return 0;
		n = (n + PAGE - 1) & ~(PAGE - 1L);
	}
	for (MD **q = &pmd.mp_mfl; *q; q = &(*q)->m_link) {
		if ((*q)->m_length > most)
			most = (*q)->m_length;
		if (n != -1 && (*q)->m_length >= n && (!best || (*q)->m_length < (*best)->m_length))
			best = q;
	}
	if (n == -1)
		return most;
	if (!best)
		return 0;
	MD *m = *best;
	if (m->m_length > n) {                  /* its lower end */
		MD *rest = m;
		if (!(m = md_new(rest->m_start, n, 0, 0)))
			return 0;
		rest->m_start += n;
		rest->m_length -= n;
	} else
		*best = m->m_link;
	m->m_own = run;
	m->m_link = pmd.mp_mal;
	pmd.mp_mal = m;
	x86_memnew(m->m_start, (ulong)m->m_length);
	return (long)m->m_start;
}

static MD **find(void *p)
{
	for (MD **q = &pmd.mp_mal; *q; q = &(*q)->m_link)
		if ((*q)->m_start == (char *)p)
			return q;
	return 0;
}

static void drop(MD **q)
{
	MD *m = *q;
	char *a = m->m_start;
	*q = m->m_link;
	give(m);
	pdx_free((PD *)a);                      /* a program that was loaded and never ran (only the address is used) */
}

long xmfree(void *p)
{
	MD **q = find(p);
	if (!q)
		return EIMBA;
	drop(q);
	return 0;
}

long xmshrink(void *p, long n)
{
	MD **q = find(p);
	if (!q)
		return EIMBA;
	MD *m = *q;
	if (n < 0 || n > m->m_length)
		return EGSBF;
	if (!n)
		return xmfree(p);
	n = (n + PAGE - 1) & ~(PAGE - 1L);
	if (n < m->m_length) {
		MD *rest = md_new(m->m_start + n, m->m_length - n, 0, 0);
		if (!rest)
			return EINTRN;
		m->m_length = n;
		give(rest);
	}
	return 0;
}

void xmchown(void *p, PD *owner)
{
	MD **q = p ? find(p) : 0;
	if (q)
		(*q)->m_own = owner;
}

void mem_release(PD *owner)
{
	for (MD **q = &pmd.mp_mal; *q;)
		if ((*q)->m_own == owner)
			drop(q);
		else
			q = &(*q)->m_link;
}

void mem_keep(PD *owner)
{
	for (MD **q = &pmd.mp_mal; *q;)
		if ((*q)->m_own == owner) {
			MD *m = *q;
			*q = m->m_link;
			md_gone(m);
		} else
			q = &(*q)->m_link;
}
