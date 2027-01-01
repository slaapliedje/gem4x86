/*
 * DOS 5 on top of GEMDOS, which was made after it: files, directories, the
 * clock and the disks go through almost unchanged. Memory and processes are
 * done here, inside the program's megabyte.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <osbind.h>
#include <mintbind.h>
#include "rundos.h"
#include "drives.h"

#define FIRST   0x0800u                 /* the first memory block; what is below is "DOS" */
#define TOP     0xA000u
#define DATA    0x0060u                 /* a segment for DOS's own things */
#define NSFT    40
#define PARA(n) (((n) + 15) >> 4)

static u32 psp;                         /* the running program's */
static u32 shell_psp;                   /* its parent's: dos_init, shell.c */
static u32 dta_s, dta_o;
static u32 exitcode, strategy;
static int verify, breakflag, lasterr, drive;

/* open files, shared by the handles that point to them */
static struct sft { int used, tos, dev, mode; } sft[NSFT];
enum { D_FILE, D_CON, D_NUL, D_AUX, D_PRN, D_EMM };

static struct level {                   /* EXEC: the parent, waiting */
	struct vm86 regs;
	u32 psp, dta_s, dta_o;
} levels[16];
static int depth;
static u32 client_psp, client_env;      /* the program in protected mode; its environment, which it sees as a selector */

/* ---- memory: blocks with a 16-byte header, 'M', the last one 'Z' ------------------------ */

static u32 bigger(void)                 /* the largest free block; free neighbours are joined */
{
	u32 b = FIRST, best = 0;
	for (;;) {
		u32 a = b * 16, n = R16(a + 3);
		while (!R16(a + 1) && M8(a) == 'M' && !R16((b + n + 1) * 16 + 1)) {
			u32 c = (b + n + 1) * 16;
			M8(a) = M8(c);
			n += R16(c + 3) + 1u;
			W16(a + 3, (u16)n);
		}
		if (!R16(a + 1) && n > best)
			best = n;
		if (M8(a) != 'M')
			return best;
		b += n + 1;
	}
}

static void cut(u32 b, u32 n)           /* block b keeps n paragraphs, the rest is free */
{
	u32 a = b * 16, old = R16(a + 3);
	if (old <= n)
		return;
	u32 c = (b + n + 1) * 16;
	M8(c) = M8(a);
	W16(c + 1, 0);
	W16(c + 3, (u16)(old - n - 1));
	M8(a) = 'M';
	W16(a + 3, (u16)n);
}

static u32 alloc(u32 n, u32 owner)      /* the segment, or 0 */
{
	u32 b = FIRST, found = 0, size = 0;
	(void)bigger();
	for (;;) {
		u32 a = b * 16, k = R16(a + 3);
		if (!R16(a + 1) && k >= n) {
			int how = (int)(strategy & 3);
			if (!found || (how == 1 && k < size) || how == 2) {
				found = b;
				size = k;
			}
		}
		if (M8(a) != 'M')
			break;
		b += k + 1;
	}
	if (!found)
		return 0;
	if ((strategy & 3) == 2 && size > n) {          /* at its end */
		cut(found, size - n - 1);
		found += size - n;
	} else
		cut(found, n);
	W16(found * 16 + 1, (u16)owner);
	return found + 1;
}

static int block_ok(u32 seg)
{
	for (u32 b = FIRST;; b += R16(b * 16 + 3) + 1u) {
		if (b + 1 == seg)
			return 1;
		if (M8(b * 16) != 'M')
			return 0;
	}
}

static int resize(u32 seg, u32 n, u32 *most)
{
	if (!block_ok(seg))
		return 9;
	u32 a = (seg - 1) * 16;
	(void)bigger();
	u32 have = R16(a + 3), all = have;
	if (M8(a) == 'M' && !R16((seg + have) * 16 + 1))
		all += R16((seg + have) * 16 + 3) + 1u;
	*most = all;
	if (n > all) {
		n = all;                                /* DOS gives what there is, and says so */
		if (n == have)
			return 8;
	}
	int r = n < all && n < *most ? 0 : 0;
	if (all > have && n > have) {
		u32 c = (seg + have) * 16;
		M8(a) = M8(c);
		W16(a + 3, (u16)all);
	}
	cut(seg - 1, n);
	return r;
}

static void free_all(u32 owner)
{
	for (u32 b = FIRST;; b += R16(b * 16 + 3) + 1u) {
		if (R16(b * 16 + 1) == owner)
			W16(b * 16 + 1, 0);
		if (M8(b * 16) != 'M')
			break;
	}
	(void)bigger();
}

/* ---- names and handles --------------------------------------------------------------------- */

static int doserr(long e)               /* GEMDOS's -33 is DOS's 2, and so on */
{
	return e <= -32 && e >= -90 ? (int)(-e - 31) : e == -13 ? 19 : e == -2 ? 21 : 31;
}

static void dos_names(char *p)          /* every name as DOS sees it: "V." is V, and what is behind the 8th and the 3rd sign isn't there */
{
	char *o = p;
	if (p[0] && p[1] == ':')
		o = p += 2;
	while (*p) {
		int n = 0, dot = 0;
		if (*p == '\\') { *o++ = *p++; continue; }
		if (*p == '.' && (p[1] == '.' || p[1] == '\\' || !p[1])) {      /* . and .. */
			while (*p == '.')
				*o++ = *p++;
			continue;
		}
		for (; *p && *p != '\\'; p++) {
			if (*p == '.') {
				if (dot)
					break;
				dot = 1;
				n = 0;
				if (p[1] && p[1] != '\\')
					*o++ = '.';
			} else if (*p != ' ' && n++ < (dot ? 3 : 8))   /* ("BLUEMAX .D01" has no space for DOS either) */
				*o++ = *p;
		}
		while (*p && *p != '\\')
			p++;
	}
	*o = 0;
}

static char *path(u32 seg, u32 off)     /* GEMDOS takes no / */
{
	static char p[2][160];
	static int w;
	char *o = p[w ^= 1];
	const char *s = (const char *)PTR(seg, off);
	int i, n = 0;
	for (i = 0; n < 159 && s[i]; i++) {
		char c = s[i] == '/' ? '\\' : s[i];
		if (c != '\\' || !n || o[n - 1] != '\\')      /* (several \ are one to DOS) */
			o[n++] = c;
	}
	o[n] = 0;
	dos_names(o);
	return o;
}

static int device(const char *p)        /* CON, NUL ... in any directory */
{
	const char *b = p;
	char n[9];
	int i;
	for (const char *q = p; *q; q++)
		if (*q == '\\' || (*q == ':' && q[1]))
			b = q + 1;
	for (i = 0; i < 8 && b[i] && b[i] != '.' && b[i] != ':'; i++)
		n[i] = b[i] >= 'a' && b[i] <= 'z' ? (char)(b[i] - 32) : b[i];
	n[i] = 0;
	if (!strcmp(n, "CON")) return D_CON;
	if (!strcmp(n, "NUL")) return D_NUL;
	if (!strcmp(n, "AUX") || !strcmp(n, "COM1") || !strcmp(n, "COM2")) return D_AUX;
	if (!strcmp(n, "PRN") || !strcmp(n, "LPT1") || !strcmp(n, "LPT2")) return D_PRN;
	if (!strcmp(n, "EMMXXXX0") && !flat_real) return D_EMM; /* (those refuse to run where there is one) */
	return D_FILE;
}

static u8 *jft(void) { return PTR(R16(psp * 16 + 0x36), R16(psp * 16 + 0x34)); }
static u32 jft_n(void) { return R16(psp * 16 + 0x32); }

static struct sft *file(u32 h)
{
	u8 *j = jft();
	return h < jft_n() && j[h] < NSFT && sft[j[h]].used ? &sft[j[h]] : NULL;
}

static int new_handle(int tos, int dev, int mode)       /* or -error */
{
	u8 *j = jft();
	u32 h;
	int s;
	for (h = 0; h < jft_n() && j[h] != 0xFF; h++)
		;
	for (s = 0; s < NSFT && sft[s].used; s++)
		;
	if (h == jft_n() || s == NSFT) {
		if (dev == D_FILE)
			(void)Fclose((short)tos);
		return -4;
	}
	sft[s] = (struct sft){ 1, tos, dev, mode };
	j[h] = (u8)s;
	return (int)h;
}

static void drop(u32 s)
{
	if (s < NSFT && sft[s].used && !--sft[s].used && sft[s].dev == D_FILE)
		(void)Fclose((short)sft[s].tos);
}

/* ---- the console -------------------------------------------------------------------------------- */

static void out(u8 c)                   /* functions 2, 6, 9: standard output */
{
	struct sft *f = file(1);
	if (f && f->dev == D_FILE)
		(void)Fwrite((short)f->tos, 1, &c);
	else if (f && f->dev == D_PRN)
		(void)Bconout(0, c);
	else if (!f || f->dev == D_CON)
		tty(c);
}

static int second = -1;                 /* the second byte of a function key */

/* a character from standard input; -1: none yet */
static int in(int check_break)
{
	struct sft *f = file(0);
	if (f && f->dev == D_FILE) {
		u8 c;
		return Fread((short)f->tos, 1, &c) == 1 ? c : 26;
	}
	if (f && f->dev == D_NUL)
		return 26;
	if (second >= 0) {
		int c = second;
		second = -1;
		return c;
	}
	int k = key_get(1);
	if (k < 0)
		return -1;
	int a = k & 0xFF;
	if (a == 0 || (a == 0xE0 && k >> 8)) {
		second = k >> 8;
		return 0;
	}
	if (a == 3 && check_break) {
		tty('^');
		tty('C');
		tty('\r');
		tty('\n');
		return -3;
	}
	return a;
}

static int in_ready(void)
{
	struct sft *f = file(0);
	return (f && f->dev != D_CON) || second >= 0 || key_get(0) >= 0;
}

/* A line, with the usual editing; -1: not finished. */
static char line[256];
static int line_n;
static int get_line(int max)
{
	for (;;) {
		int c = in(1);
		if (c == -1 || c == -3)
			return c;
		if (c == 0) {
			while (in(0) == -1)
				;
			continue;
		}
		if (c == '\r')
			return line_n;
		if (c == 8 || c == 127) {
			if (line_n) {
				line_n--;
				tty(8); tty(' '); tty(8);
			}
		} else if (c == 27) {
			while (line_n) {
				line_n--;
				tty(8); tty(' '); tty(8);
			}
		} else if (line_n < max - 1) {
			line[line_n++] = (char)c;
			tty((u8)c);
		} else
			tty(7);
	}
}

/* ---- processes ------------------------------------------------------------------------------------ */

static void set_dta(u32 s, u32 o)
{
	dta_s = s;
	dta_o = o;
	Fsetdta((_DTA *)PTR(s, o));
}

static void fcb_name(const char **s, u8 *fcb)   /* one word of the command line as an FCB */
{
	const char *p = *s;
	while (*p == ' ' || *p == '\t' || *p == ',' || *p == ';' || *p == '=')
		p++;
	memset(fcb, 0, 16);
	memset(fcb + 1, ' ', 11);
	if (p[0] && p[1] == ':') {
		fcb[0] = (u8)((p[0] & 0xDF) - 'A' + 1);
		p += 2;
	}
	for (int part = 0; part < 2; part++) {
		int at = part ? 9 : 1, max = part ? 3 : 8, n = 0;
		for (; *p > ' ' && !strchr(".,;=/\\:<>|\"", *p); p++) {
			if (*p == '*')
				while (n < max)
					fcb[at + n++] = '?';
			else if (n < max)
				fcb[at + n++] = (u8)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
		}
		if (part || *p != '.')
			break;
		p++;
	}
	*s = p;
}

/* A program segment prefix at seg, for a program of n paragraphs. */
static void make_psp(u32 seg, u32 n, u32 env, const u8 *tail, u32 parent)
{
	u32 a = seg * 16;
	memset(mem + a, 0, 256);
	M8(a) = 0xCD;
	M8(a + 1) = 0x20;
	W16(a + 2, (u16)(seg + n));
	M8(a + 5) = 0x9A;                       /* CP/M's far call: to an INT 21h */
	W16(a + 6, 0x0050);
	W16(a + 8, (u16)seg);
	memcpy(mem + a + 0x0A, mem + 0x22 * 4, 12);     /* vectors 22h to 24h */
	W16(a + 0x16, (u16)parent);
	memset(mem + a + 0x18, 0xFF, 20);
	W16(a + 0x2C, (u16)env);
	W16(a + 0x32, 20);
	W16(a + 0x34, 0x18);
	W16(a + 0x36, (u16)seg);
	W32(a + 0x38, 0xFFFFFFFF);
	M8(a + 0x50) = 0xCD;
	M8(a + 0x51) = 0x21;
	M8(a + 0x52) = 0xCB;
	u32 len = tail[0] > 126 ? 126 : tail[0];
	M8(a + 0x80) = (u8)len;
	memcpy(mem + a + 0x81, tail + 1, len);
	M8(a + 0x81 + len) = '\r';
	char t[128];
	memcpy(t, tail + 1, len);
	t[len] = 0;
	const char *s = t;
	fcb_name(&s, mem + a + 0x5C);
	while (*s > ' ')
		s++;
	fcb_name(&s, mem + a + 0x6C);
}

/* An environment block: strings, 0, 1, the program's full name. */
static u32 make_env(const u8 *src, u32 len, const char *prog)
{
	char full[160];
	if (prog[0] && prog[1] == ':')
		snprintf(full, sizeof full, "%s", prog);
	else {
		char cwd[128];
		int d = Dgetdrv();
		(void)Dgetpath(cwd, 0);
		if (prog[0] == '\\')
			cwd[0] = 0;
		snprintf(full, sizeof full, "%c:%s%s%s", 'A' + d, cwd, prog[0] == '\\' ? "" : "\\", prog);
	}
	for (char *p = full; *p; p++)
		if (*p >= 'a' && *p <= 'z')
			*p = (char)(*p - 32);
	u32 seg = alloc(PARA(len + 4 + (u32)strlen(full)), 8);
	if (!seg)
		return 0;
	u8 *e = mem + seg * 16;
	memcpy(e, src, len);
	e[len] = 1;
	e[len + 1] = 0;
	strcpy((char *)e + len + 2, full);
	return seg;
}

static long rd(int h, u32 lin, u32 n)   /* into the megabyte */
{
	if (lin >= 0x100000)
		return 0;
	if (n > 0x100000 - lin)
		n = 0x100000 - lin;
	return Fread((short)h, (long)n, mem + lin);
}

/* Load and start (mode 0) or only load (1) a program, or an overlay (3).
 * Returns a DOS error, or 0. */
static void inherit(u32 seg)            /* the child gets the parent's handles */
{
	u8 *from = jft(), *to = mem + seg * 16 + 0x18;
	for (u32 i = 0; i < 20 && i < jft_n(); i++)
		if (from[i] < NSFT && sft[from[i]].used && !(sft[from[i]].mode & 0x80)) {
			to[i] = from[i];
			sft[from[i]].used++;
		}
}

/* Does it go into protected mode for a moment, for segments of 4 GB (cpu86.c: cpu86_flat)? Those ask first whether they
 * are in protected mode already, and give up: a program can't be told otherwise, the processor answers SMSW itself.
 * So the question is taken out. MOV EAX,1; MOV CR0,EAX is not how DOS extenders go there, which keep the other bits. */
static void flat_look(u8 *p, u32 n)
{
	static const u8 go[9] = { 0x66, 0xB8, 1, 0, 0, 0, 0x0F, 0x22, 0xC0 };
	u32 i;
	for (i = 0; i + 9 < n && (p[i] != 0x66 || memcmp(p + i, go, 9)); i++)
		;
	if (i + 9 >= n)
		return;
	flat_real = 1;
	for (i = 0; i + 5 < n; i++)
		if (p[i] == 0x0F && p[i + 1] == 1 && p[i + 2] == 0xE0 && (p[i + 3] == 0xA9 || p[i + 3] == 0x25 || (p[i + 3] == 0x66 && p[i + 4] == 0x83))) {
			p[i] = 0x31;                    /* SMSW AX (then TEST or AND of bit 0): XOR AX,AX; NOP */
			p[i + 1] = 0xC0;
			p[i + 2] = 0x90;
		}
}

static int load(const char *name, int mode, u32 envseg, const u8 *tail, u32 pb)
{
	static u8 hdr[28];
	long h = Fopen(name, 0);
	if (h < 0)
		return doserr(h);
	long size = Fseek(0, (short)h, 2);
	(void)Fseek(0, (short)h, 0);
	long got = Fread((short)h, 28, hdr);
	int exe = got == 28 && ((hdr[0] == 'M' && hdr[1] == 'Z') || (hdr[0] == 'Z' && hdr[1] == 'M'));
#define H(i) ((u32)(hdr[i] | hdr[(i) + 1] << 8))
	u32 image, head = 0, reloc = 0, nrel = 0, seg = 0, base, n = 0, env = 0;
	if (exe) {
		head = H(8) * 16;
		image = H(4) * 512 - (H(2) ? 512 - (H(2) & 511) : 0);
		image = image > head ? image - head : 0;
		if (image > (u32)size - head)
			image = (u32)size - head;
		reloc = H(24);
		nrel = H(6);
	} else
		image = (u32)size;

	u32 at = R16(pb), by = R16(pb + 2);     /* an overlay's; it may be loaded over them */
	if (mode == 3) {
		base = at;
		(void)Fseek((long)head, (short)h, 0);
		(void)rd((int)h, base * 16, image);
		base = by;
	} else {
		if (!exe && image > 0xFF00) {
			(void)Fclose((short)h);
			return 11;
		}
		const u8 *src = mem + (envseg ? envseg : client_psp && client_psp == psp ? client_env : R16(psp * 16 + 0x2C)) * 16;
		u32 len = 0;
		while (src[len] || src[len + 1])
			len++;
		len += 2;
		static u8 copy[32768];
		if (len > sizeof copy)
			len = sizeof copy;
		memcpy(copy, src, len);
		env = make_env(copy, len, name);
		u32 most = bigger(), need = PARA(image) + 16;
		n = exe ? need + H(12) : most;
		if (n > most || n < need)
			n = most;
		if (!env || most < need + (exe ? H(10) : 16) || !(seg = alloc(n, 8))) {
			if (env)
				W16((env - 1) * 16 + 1, 0);
			(void)Fclose((short)h);
			return 8;
		}
		W16((env - 1) * 16 + 1, (u16)seg);     /* both belong to the new program */
		W16((seg - 1) * 16 + 1, (u16)seg);
		const char *b = name;
		for (const char *q = name; *q; q++)
			if (*q == '\\' || *q == ':')
				b = q + 1;
		for (int i = 0; i < 8; i++)
			M8((seg - 1) * 16 + 8 + (u32)i) = (u8)(*b && *b != '.' ? *b++ : 0);
		make_psp(seg, n, env, tail, psp);
		base = seg + 16;
		if (exe && !H(10) && !H(12))            /* wants to be at the top of its memory */
			base = seg + n - PARA(image);
		(void)Fseek((long)head, (short)h, 0);
		(void)rd((int)h, base * 16, image);
	}
	if (exe && nrel) {
		(void)Fseek((long)reloc, (short)h, 0);
		while (nrel) {
			static u8 r[256];
			u32 k = nrel > 64 ? 64 : nrel;
			if (Fread((short)h, (long)k * 4, r) != (long)k * 4)
				break;
			u32 to = mode == 3 ? at : base;
			for (u32 i = 0; i < k; i++) {
				u32 o = (u32)(r[4 * i] | r[4 * i + 1] << 8), s = (u32)(r[4 * i + 2] | r[4 * i + 3] << 8);
				u32 a = LIN(to + s, o);
				W16(a, (u16)(R16(a) + base));
			}
			nrel -= k;
		}
	}
	(void)Fclose((short)h);
	flat_look(mem + base * 16, exe ? image : 0);
	if (mode == 3)
		return 0;

	if (psp)
		inherit(seg);
	u32 ss, sp, cs, ip;
	if (exe) {
		ss = base + H(14); sp = H(16);
		cs = base + H(22); ip = H(20);
	} else {
		ss = cs = seg;
		sp = n >= 0x1000 ? 0xFFFE : n * 16 - 2;
		ip = 0x100;
		W16(LIN(ss, sp), 0);
	}
	if (mode == 1) {
		W16(pb + 14, (u16)(sp - 2));
		W16(pb + 16, (u16)ss);
		W16(LIN(ss, sp - 2), 0);
		W16(pb + 18, (u16)ip);
		W16(pb + 20, (u16)cs);
		psp = seg;
		return 0;
	}
	if (depth == 16)
		return 8;
	levels[depth++] = (struct level){ cpu, psp, dta_s, dta_o };
	psp = seg;
	set_dta(seg, 0x80);
	u32 m = cpu.mem;
	memset(&cpu, 0, sizeof cpu);
	cpu.vga = hw != 0;                      /* the card is lent to us already */
	cpu.mem = m;
	cpu.cs = cs & 0xFFFF;
	cpu.eip = ip;
	cpu.ss = ss & 0xFFFF;
	cpu.esp = sp;
	cpu.ds = cpu.es = seg;
	cpu.edx = seg;
	cpu.ecx = 0xFF;
	cpu.esi = ip;
	cpu.edi = sp;
	cpu.eflags = FL_I;
	return 0;
}

static int finish(u32 code, u32 how, u32 keep)          /* the running program ends */
{
	u32 me = psp, a = me * 16;
	exitcode = (how << 8) | (code & 0xFF);
	if (how != 3) {
		u8 *j = jft();
		for (u32 i = 0; i < jft_n(); i++)
			if (j[i] != 0xFF) {
				drop(j[i]);
				j[i] = 0xFF;
			}
		free_all(me);
	} else {
		u32 most;
		(void)resize(me, keep, &most);
	}
	memcpy(mem + 0x22 * 4, mem + a + 0x0A, 12);
	int nested = client_psp && client_psp == me && how != 3;     /* (a resident one keeps it: RTM) */
	if (nested) {                           /* a DOS extender's program */
		client_psp = 0;
		dpmi_end();
	}
	depth--;
	if (depth <= 0 && shell_on) {           /* the batch file goes on */
		psp = shell_psp;
		set_dta(psp, 0x80);
		shell_level = code & 0xFF;
		if (shell_more())
			top_level();
	}
	if (depth <= 0)
		quit((int)(code & 0xFF));
	cpu = levels[depth].regs;
	cpu.vga = hw != 0;                      /* (the one that ended may have opened the screen) */
	psp = levels[depth].psp;
	set_dta(levels[depth].dta_s, levels[depth].dta_o);
	set_carry(0);
	SETAX(0);
	if (nested) {                                   /* its calls of ours are left where they are */
		cpu.eip = (cpu.eip + 1) & 0xFFFF;
		top_level();
	}
	return DONE;                                    /* the parent's EXEC returns */
}

u32 dos_psp(void)
{
	client_psp = psp;
	client_env = R16(psp * 16 + 0x2C);
	return psp;
}
u32 dos_alloc(u32 n, u32 *most)
{
	u32 s = alloc(n, psp);
	*most = s ? 0 : bigger();
	return s;
}
void dos_free(u32 seg)
{
	if (block_ok(seg))
		W16((seg - 1) * 16 + 1, 0);
}
int dos_resize(u32 seg, u32 n, u32 *most) { return !resize(seg, n, most) && n <= *most; }
void dos_exit(u32 code)
{
	(void)finish(code, 0, 0);
	top_level();
}

static int exec(void)
{
	char *name = path(cpu.ds, DX);
	u32 pb = LIN(cpu.es, BX);
	int mode = (int)AL;
	const u8 *tail = NULL;
	static u8 t[130];
	static char prog[160];
	if (mode != 3) {
		tail = PTR(R16(pb + 4), R16(pb + 2));
		const char *b = name;
		for (const char *q = name; *q; q++)
			if (*q == '\\' || *q == ':')
				b = q + 1;
		/* COMMAND.COM /C program arguments: there is none, so start the program */
		if (!strncasecmp(b, "COMMAND.", 8) && Fsfirst(name, 0) < 0) {
			char s[130], *p = s;
			memcpy(s, tail + 1, tail[0]);
			s[tail[0]] = 0;
			while (*p == ' ')
				p++;
			if (p[0] != '/' || (p[1] | 32) != 'c')
				return 2;
			p += 2;
			while (*p == ' ')
				p++;
			char *e = p;
			while (*e > ' ')
				e++;
			t[0] = (u8)strlen(e);
			memcpy(t + 1, e, strlen(e) + 1);
			*e = 0;
			static const char *const ext[] = { "", ".COM", ".EXE" };
			int i;
			for (i = 0; i < 3; i++) {
				snprintf(prog, sizeof prog, "%s%s", p, ext[i]);
				if (Fsfirst(prog, 0) == 0)
					break;
			}
			Fsetdta((_DTA *)PTR(dta_s, dta_o));
			if (i == 3)
				return 2;
			name = prog;
			tail = t;
		}
		Fsetdta((_DTA *)PTR(dta_s, dta_o));
	}
	return load(name, mode, mode == 3 ? 0 : R16(pb), tail, pb);
}

/* ---- INT 21h ------------------------------------------------------------------------------------------ */

static int fail(int e)
{
#ifdef TRACE
	fprintf(stderr, "FAIL %d: ax%04x cx%04x %.60s\r\n", e, AX, CX, (AH >= 0x39 && AH < 0x44) || AH == 0x4E ? (char *)PTR(cpu.ds, DX) : "");
#endif
	lasterr = e;
	SETAX((u32)e);
	set_carry(1);
	return DONE;
}

static int result(long r)               /* a GEMDOS value or error, for ax */
{
	if (r < 0)
		return fail(doserr(r));
	SETAX((u32)r);
	set_carry(0);
	return DONE;
}

static int opened(long h, int mode)
{
	if (h < 0)
		return fail(doserr(h));
	int d = new_handle((int)h, D_FILE, mode);
	return d < 0 ? fail(-d) : result(d);
}

static int f_read(void)
{
	struct sft *f = file(BX);
	if (!f)
		return fail(6);
	u8 *to = PTR(cpu.ds, DX);
	u32 n = CX;
	if (f->dev == D_FILE) {
		long r = n ? Fread((short)f->tos, (long)n, to) : 0;
		u32 a = LIN(cpu.ds, DX);
		if (r > 0 && hw && a >= 0xA0000 && a < 0xC0000) /* straight onto the screen */
			memcpy(linear(a), to, a + (u32)r <= 0xC0000 ? (u32)r : 0xC0000 - a);
		return result(r);
	}
	if (f->dev != D_CON || !n)
		return result(0);
	static int left, at;                    /* a line that didn't fit */
	if (!left) {
		int k = get_line(126);
		if (k == -3)
			return finish(0, 1, 0);
		if (k < 0)
			return AGAIN;
		line[k] = '\r';
		line[k + 1] = '\n';
		left = k + 2;
		at = 0;
		line_n = 0;
		tty('\r');
		tty('\n');
	}
	if (n > (u32)left)
		n = (u32)left;
	memcpy(to, line + at, n);
	at += (int)n;
	left -= (int)n;
	return result((long)n);
}

static int f_write(void)
{
	struct sft *f = file(BX);
	const u8 *p = PTR(cpu.ds, DX);
	if (!f)
		return fail(6);
	switch (f->dev) {
	case D_CON:
		for (u32 i = 0; i < CX; i++)
			tty(p[i]);
		break;
	case D_PRN: case D_AUX:
		for (u32 i = 0; i < CX; i++)
			(void)Bconout(f->dev == D_PRN ? 0 : 1, p[i]);
		break;
	case D_FILE:
		if (!CX) {                      /* cut the file here */
			long to = Fseek(0, (short)f->tos, 1), r = Fcntl((short)f->tos, (long)&to, 0x4604);
			return r < 0 ? fail(5) : result(0);
		}
		return result(Fwrite((short)f->tos, (long)CX, p));
	}
	return result((long)CX);
}

static int ioctl(void)
{
	static const u16 info[6] = { 0, 0x80D3, 0x8084, 0x80C0, 0xA0C0, 0xC0C0 };
	struct sft *f;
	switch (AL) {
	case 0:
		if (!(f = file(BX)))
			return fail(6);
		SET16(cpu.edx, f->dev ? info[f->dev] : (u32)drive);
		return result((long)DX);
	case 1: return file(BX) ? result(0) : fail(6);
	case 6: case 7:
		if (!(f = file(BX)))
			return fail(6);
		SETAL(f->dev != D_CON || AL == 7 || in_ready() ? 0xFF : 0);
		set_carry(0);
		return DONE;
	case 8: return result(BL == 1 || BL == 2 ? 0 : 1);      /* 1: a fixed disk */
	case 9: case 0x0A: SET16(cpu.edx, 0); return result(0);
	case 0x0E: SETAL(0); set_carry(0); return DONE;
	}
	return fail(1);
}

/* Files by control block, DOS 1's way: the name, position and size are in the
 * program's memory. The GEMDOS handle is in the block's reserved bytes. */
static void fcb_path(const u8 *f, char *o)
{
	if (f[0])
		o += sprintf(o, "%c:", 'A' + f[0] - 1);
	for (int i = 1; i < 9 && f[i] != ' '; i++)
		*o++ = (char)f[i];
	if (f[9] != ' ')
		*o++ = '.';
	for (int i = 9; i < 12 && f[i] != ' '; i++)
		*o++ = (char)f[i];
	*o = 0;
}

/* GEMDOS has written a search's answer into the program's DTA in the host's byte order: time, date and size go into
 * the program's (le.h) on a big-endian host (dos4v4's 68080). The 21 bytes before are GEMDOS's own. */
static long found(long r)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	if (r == 0) {
		u8 *d = PTR(dta_s, dta_o);
		u16 t, dt;
		u32 n;
		memcpy(&t, d + 22, 2);
		memcpy(&dt, d + 24, 2);
		memcpy(&n, d + 26, 4);
		wr16(d + 22, t);
		wr16(d + 24, dt);
		wr32(d + 26, n);
	}
#endif
	return r;
}

static int fcb_found(u32 o)             /* the answer of a search, as a block in the DTA */
{
	static _DTA d;
	static int ext;
	u8 *f = PTR(cpu.ds, DX), *t = mem + o;
	char p[24];
	long r;
	Fsetdta(&d);
	if (AH == 0x11) {
		ext = f[0] == 0xFF;
		fcb_path(ext ? f + 7 : f, p);
		r = Fsfirst(p, ext ? f[6] : 0);
	} else
		r = Fsnext();
	Fsetdta((_DTA *)PTR(dta_s, dta_o));
	if (r < 0)
		return 0xFF;
	if (ext) {
		memset(t, 0, 7);
		t[0] = 0xFF;
		t[6] = (u8)d.dta_attribute;
		f += 7;
		t += 7;
	}
	const char *n = d.dta_name;
	fcb_name(&n, t);
	t[0] = (u8)(f[0] ? f[0] : drive + 1);   /* then a directory entry */
	t[12] = (u8)d.dta_attribute;
	memset(t + 13, 0, 10);
	wr16(t + 23, (u16)d.dta_time);
	wr16(t + 25, (u16)d.dta_date);
	wr16(t + 27, 0);
	wr32(t + 29, (u32)d.dta_size);
	return 0;
}

static u32 by_fcb(u32 fn)
{
	u8 *f = PTR(cpu.ds, DX);
	char p[24], q[24];
	if (fn == 0x11 || fn == 0x12)
		return (u32)fcb_found(LIN(dta_s, dta_o));
	if (f[0] == 0xFF)
		f += 7;
#define FR16(o) rd16(f + (o))
#define FR32(o) rd32(f + (o))
#define FW16(o, v) wr16(f + (o), (v))
#define FW32(o, v) wr32(f + (o), (v))
	short h = (short)FR16(24);
	u32 rs = FR16(14) ? FR16(14) : 128;
	switch (fn) {
	case 0x0F: case 0x16: {
		fcb_path(f, p);
		long r = fn == 0x16 ? Fcreate(p, 0) : Fopen(p, 2);
		if (r < 0 && fn == 0x0F)
			r = Fopen(p, 0);                /* read-only */
		if (r < 0)
			return 0xFF;
		_DOSTIME t;
		if (!f[0])
			f[0] = (u8)(drive + 1);
		FW16(12, 0);
		FW16(14, 128);
		FW32(16, (u32)Fseek(0, (short)r, 2));
		(void)Fdatime(&t, (short)r, 0);
		FW16(20, t.date);
		FW16(22, t.time);
		FW16(24, (u16)r);
		FW16(26, 0x4346);                       /* ours: open */
		return 0;
	}
	case 0x10:
		if (FR16(26) == 0x4346)
			(void)Fclose(h);
		FW16(26, 0);
		return 0;
	case 0x13: {
		static _DTA d;
		int n = 0;
		fcb_path(f, p);
		Fsetdta(&d);
		for (long r = Fsfirst(p, 0); r == 0; r = Fsnext()) {
			sprintf(q, "%.2s%s", f[0] ? p : "", d.dta_name);
			n += Fdelete(q) == 0;
		}
		Fsetdta((_DTA *)PTR(dta_s, dta_o));
		return n ? 0 : 0xFF;
	}
	case 0x17:
		fcb_path(f, p);
		f[16] = f[0];
		fcb_path(f + 16, q);
		return Frename(0, p, q) < 0 ? 0xFF : 0;
	case 0x23: {
		fcb_path(f, p);
		long r = Fopen(p, 0);
		if (r < 0)
			return 0xFF;
		FW32(33, ((u32)Fseek(0, (short)r, 2) + rs - 1) / rs);
		(void)Fclose((short)r);
		return 0;
	}
	case 0x24: FW32(33, FR16(12) * 128u + f[32]); return 0;
	}
	/* reading and writing: one record, or CX of them */
	if (FR16(26) != 0x4346)
		return 1;
	int seq = fn == 0x14 || fn == 0x15, block = fn >= 0x27, wr = fn == 0x15 || fn == 0x22 || fn == 0x28;
	u32 rec = seq ? FR16(12) * 128u + f[32] : FR32(33), n = block ? CX : 1, a = LIN(dta_s, dta_o);
	long want = (long)(n * rs), got;
	if (want > (long)(0x100000 - a))
		want = (long)(0x100000 - a);
	if (Fseek((long)(rec * rs), h, 0) < 0)
		got = 0;
	else
		got = wr ? Fwrite(h, want, mem + a) : Fread(h, want, mem + a);
	if (got < 0)
		got = 0;
	if (!wr && got % (long)rs)                      /* the last record is filled up */
		memset(mem + a + got, 0, rs - (u32)got % rs);
	if (!wr && hw && a >= 0xA0000 && a < 0xC0000)   /* straight onto the screen (Ultima II's pictures) */
		memcpy(linear(a), mem + a, a + (u32)got <= 0xC0000 ? (u32)got : 0xC0000 - a);
	u32 done = ((u32)got + (wr ? 0 : rs - 1)) / rs;
	if (block) {
		SET16(cpu.ecx, done);
		FW32(33, rec + done);
	}
	if (block || seq) {
		rec += done;
		FW16(12, (u16)(rec / 128));
		f[32] = (u8)(rec % 128);
	} else {
		FW16(12, (u16)(rec / 128));
		f[32] = (u8)(rec % 128);
	}
	if (wr) {
		u32 end = (u32)Fseek(0, h, 1);
		if (end > FR32(16))
			FW32(16, end);
	}
	return got == want ? 0 : wr ? 1 : got % (long)rs ? 3 : 1;
}

static int dos21(void)
{
	u32 fn = AH;
	struct sft *f;
	int c;
	switch (fn) {
	case 0x00: return finish(0, 0, 0);
	case 0x01: case 0x07: case 0x08:
		c = in(fn != 7);
		if (c == -1) return AGAIN;
		if (c == -3) return finish(0, 1, 0);
		if (fn == 1) out((u8)c);
		SETAL(c);
		break;
	case 0x02: out((u8)DL); SETAL(DL); break;
	case 0x04: (void)Bconout(1, DL); break;
	case 0x05: (void)Bconout(0, DL); break;
	case 0x06:
		if (DL != 0xFF) {
			out((u8)DL);
			SETAL(DL);
			break;
		}
		if (!in_ready()) {
			static u32 idle;
			if (++idle > 200) {
				idle = 0;
				nap();
			}
			set_zero(1);
			SETAL(0);
			break;
		}
		SETAL(in(0));
		set_zero(0);
		break;
	case 0x09:
		for (u32 a = LIN(cpu.ds, DX); M8(a) != '$'; a = (a + 1) & 0xFFFFF)
			out(M8(a));
		SETAL('$');
		break;
	case 0x0A: {
		u8 *b = PTR(cpu.ds, DX);
		if (!b[0]) break;
		c = get_line(b[0]);
		if (c == -1) return AGAIN;
		if (c == -3) return finish(0, 1, 0);
		b[1] = (u8)c;
		memcpy(b + 2, line, (size_t)c);
		b[2 + c] = '\r';
		line_n = 0;
		tty('\r');
		break;
	}
	case 0x0B: SETAL(in_ready() ? 0xFF : 0); break;
	case 0x0C:
		while (key_get(1) >= 0)
			;
		second = -1;
		c = (int)AL;
		if (c == 1 || c == 6 || c == 7 || c == 8 || c == 0x0A) {
			SETH(cpu.eax, c);
			return dos21();
		}
		SETAL(0);
		break;
	case 0x0D: break;
	case 0x0E:
		if (DL < 26 && Drvmap() >> DL & 1) {
			(void)Dsetdrv((short)DL);
			drive = (int)DL;
		}
		SETAL(26);
		break;
	case 0x0F: case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17:
	case 0x21: case 0x22: case 0x23: case 0x24: case 0x27: case 0x28:
		SETAL(by_fcb(fn));
		break;
	case 0x19: SETAL(drive); break;
	case 0x1A: set_dta(cpu.ds, DX); break;
	case 0x25: W16(4 * AL, (u16)DX); W16(4 * AL + 2, (u16)cpu.ds); break;
	case 0x26: make_psp(DX, 0x1000, R16(psp * 16 + 0x2C), mem + psp * 16 + 0x80, psp); break;
	case 0x29: {
		const char *s0 = (const char *)PTR(cpu.ds, SI), *s = s0;
		u8 *b = PTR(cpu.es, DI), was = b[0];
		fcb_name(&s, b);
		if (!b[0] && (AL & 2)) b[0] = was;
		SET16(cpu.esi, SI + (u32)(s - s0));
		SETAL(memchr(b + 1, '?', 11) ? 1 : b[0] && !(Drvmap() >> (b[0] - 1) & 1) ? 0xFF : 0);
		break;
	}
	case 0x2A: {
		u32 d = (u32)Tgetdate(), y = 1980 + (d >> 9 & 127), m = d >> 5 & 15, day = d & 31;
		static const u8 t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
		u32 yy = m < 3 ? y - 1 : y;
		SET16(cpu.ecx, y);
		SET16(cpu.edx, m << 8 | day);
		SETAL((yy + yy / 4 - yy / 100 + yy / 400 + t[(m + 11) % 12] + day) % 7);
		break;
	}
	case 0x2B: SETAL(Tsetdate((short)((CX - 1980) << 9 | DH << 5 | DL)) < 0 ? 0xFF : 0); break;
	case 0x2C: {
		u32 t = (u32)Tgettime();
		SET16(cpu.ecx, (t >> 11 & 31) << 8 | (t >> 5 & 63));
		SET16(cpu.edx, (t & 31) * 2 << 8 | (hz200() % 200) / 2);
		break;
	}
	case 0x2D: SETAL(Tsettime((short)(CH << 11 | CL << 5 | DH / 2)) < 0 ? 0xFF : 0); break;
	case 0x2E: verify = (int)AL; break;
	case 0x2F: cpu.es = dta_s; SET16(cpu.ebx, dta_o); break;
	case 0x30: SETAX(0x0005); SET16(cpu.ebx, 0); SET16(cpu.ecx, 0); break;
	case 0x31: return finish(AL, 3, DX < 6 ? 6 : DX);
	case 0x33:
		if (AL == 0) SETL(cpu.edx, breakflag);
		else if (AL == 1) breakflag = (int)DL;
		else if (AL == 5) SETL(cpu.edx, 3);
		else if (AL == 6) { SET16(cpu.ebx, 0x0005); SET16(cpu.edx, 0); }
		break;
	case 0x34: cpu.es = DATA; SET16(cpu.ebx, 0x10); break;          /* "in DOS": always 0 */
	case 0x35: SET16(cpu.ebx, R16(4 * AL)); cpu.es = R16(4 * AL + 2); break;
	case 0x36: {
		_DISKINFO d;
		if (Dfree(&d, (short)DL) < 0) {
			SETAX(0xFFFF);
			break;
		}
		u32 sec = (u32)d.b_clsiz * (u32)d.b_secsiz / 512, fr = (u32)d.b_free, tot = (u32)d.b_total;
		while (sec < 64 && tot > 0xFFFF) {      /* DOS counts clusters in 16 bits */
			sec *= 2;
			fr /= 2;
			tot /= 2;
		}
		SETAX(sec);
		SET16(cpu.ebx, fr > 0xFFFF ? 0xFFFF : fr);
		SET16(cpu.ecx, 512);
		SET16(cpu.edx, tot > 0xFFFF ? 0xFFFF : tot);
		break;
	}
	case 0x37: if (!AL) SET16(cpu.edx, '/'); SETAL(0); break;
	case 0x38: {
		static const u8 usa[24] = { 0, 0, '$', 0, 0, 0, 0, ',', 0, '.', 0, '-', 0, ':', 0, 0, 2, 0, 0, 0, 0, 0, ',', 0 };
		if (DX != 0xFFFF)
			memcpy(PTR(cpu.ds, DX), usa, sizeof usa);
		SET16(cpu.ebx, 1);
		return result(1);
	}
	case 0x39: return result(Dcreate(path(cpu.ds, DX)));
	case 0x3A: return result(Ddelete(path(cpu.ds, DX)));
	case 0x3B: {
		char *p = path(cpu.ds, DX);
		if (p[0] && p[1] == ':') {              /* another drive's directory: GEMDOS wants to be there */
			int d = (p[0] & 0xDF) - 'A', now = Dgetdrv();
			if (d < 0 || d > 25 || !(Drvmap() >> d & 1))
				return fail(3);
			(void)Dsetdrv((short)d);
			long r = Dsetpath(p + 2);
			(void)Dsetdrv((short)now);
			return result(r);
		}
		return result(Dsetpath(p));
	}
	case 0x3C: case 0x5B: {
		char *p = path(cpu.ds, DX);
		int d = device(p);
		if (d)
			return (c = new_handle(-1, d, 2)) < 0 ? fail(-c) : result(c);
		if (fn == 0x5B) {
			long h = Fopen(p, 0);
			if (h >= 0) {
				(void)Fclose((short)h);
				return fail(0x50);
			}
		}
		return opened(Fcreate(p, (short)(CX & 0x27)), 2);
	}
	case 0x3D: {
		char *p = path(cpu.ds, DX);
		int d = device(p);
		if (d)
			return (c = new_handle(-1, d, (int)AL)) < 0 ? fail(-c) : result(c);
		return opened(Fopen(p, (short)(AL & 3)), (int)AL);
	}
	case 0x3E:
		if (!file(BX))
			return fail(6);
		drop(jft()[BX]);
		jft()[BX] = 0xFF;
		set_carry(0);
		break;
	case 0x3F: return f_read();
	case 0x40: return f_write();
	case 0x41: return result(Fdelete(path(cpu.ds, DX)));
	case 0x42: {
		if (!(f = file(BX)))
			return fail(6);
		if (f->dev) {
			SET16(cpu.edx, 0);
			return result(0);
		}
		/* DOS can stand behind the end; GEMDOS can't: the file grows when it is written anyway */
		long to = (long)(CX << 16 | DX), r;
		r = Fseek(to, (short)f->tos, (short)AL);
		if (r < 0) {
			long now = Fseek(0, (short)f->tos, 1), end = Fseek(0, (short)f->tos, 2);
			long want = AL == 0 ? to : AL == 1 ? now + to : end + to;
			if (want > end && (f->mode & 3)) {
				static const u8 zero[512];
				for (long n = want - end; n > 0; n -= 512)
					if (Fwrite((short)f->tos, n > 512 ? 512 : n, zero) <= 0)
						break;
				r = Fseek(0, (short)f->tos, 1);
			} else {
				(void)Fseek(now, (short)f->tos, 0);
				return fail(want < 0 ? 1 : 25);
			}
		}
		SET16(cpu.edx, (u32)r >> 16);
		SETAX((u32)r);
		set_carry(0);
		break;
	}
	case 0x43: {
		char *p = path(cpu.ds, DX);
		long r = Fattrib(p, (short)(AL & 1), (short)(CX & 0x27));
		if (r < 0) {                            /* a directory? GEMDOS only tells of files */
			static _DTA d;
			Fsetdta(&d);
			long k = AL ? r : Fsfirst(p, 0x37);
			Fsetdta((_DTA *)PTR(dta_s, dta_o));
			if (k < 0)
				return fail(doserr(r));
			r = d.dta_attribute;
		}
		if (!AL)
			SET16(cpu.ecx, (u32)r);
		return result(r);
	}
	case 0x44: return ioctl();
	case 0x45: case 0x46: {
		u8 *j = jft();
		u32 to = CX;
		if (!file(BX))
			return fail(6);
		if (fn == 0x45)
			for (to = 0; to < jft_n() && j[to] != 0xFF; to++)
				;
		if (to >= jft_n())
			return fail(4);
		if (j[to] == j[BX])
			return result(0);
		if (j[to] != 0xFF)
			drop(j[to]);
		j[to] = j[BX];
		sft[j[to]].used++;
		return result((long)to);
	}
	case 0x47: {
		char p[160];
		long r = Dgetpath(p, (short)DL);
		if (r < 0)
			return fail(15);
		strcpy((char *)PTR(cpu.ds, SI), p[0] == '\\' ? p + 1 : p);
		return result(0x100);
	}
	case 0x48: {
		u32 s = alloc(BX, psp);
		if (!s) {
			SET16(cpu.ebx, bigger());
			return fail(8);
		}
		return result((long)s);
	}
	case 0x49:
		if (!block_ok(cpu.es & 0xFFFF))
			return fail(9);
		W16(((cpu.es & 0xFFFF) - 1) * 16 + 1, 0);
		set_carry(0);
		break;
	case 0x4A: {
		u32 most = 0, want = BX;
		int e = resize(cpu.es & 0xFFFF, want, &most);
		if (!e && want > most)
			e = 8;
		if (e) {
			SET16(cpu.ebx, most);
			return fail(e);
		}
		set_carry(0);
		break;
	}
	case 0x4B: {
		u32 before = AL;
		int e = exec();
		if (e)
			return fail(e);
		if (before == 0)
			return STAY;                    /* the new program runs */
		set_carry(0);
		break;
	}
	case 0x4C: return finish(AL, 0, 0);
	case 0x4D: SETAX(exitcode); exitcode = 0; set_carry(0); break;
	case 0x4E: return result(found(Fsfirst(path(cpu.ds, DX), (short)(CX & 0x3F))));
	case 0x4F: return result(found(Fsnext()));
	case 0x50: psp = BX; break;
	case 0x51: case 0x62: SET16(cpu.ebx, psp); break;
	case 0x52: cpu.es = DATA; SET16(cpu.ebx, 0x26); break;
	case 0x54: SETAL(verify); break;
	case 0x55:                              /* undocumented: a child at DX, up to segment SI, which runs from now on (Phar Lap 286) */
		make_psp(DX, 0, R16(psp * 16 + 0x2C), mem + psp * 16 + 0x80, psp);
		W16(DX * 16 + 2, (u16)SI);
		inherit(DX);
		psp = DX;
		break;
	case 0x56: return result(Frename(0, path(cpu.ds, DX), path(cpu.es, DI)));
	case 0x57: {
		_DOSTIME t;
		if (!(f = file(BX)))
			return fail(6);
		if (f->dev)
			return result(0);
		t.time = (u16)CX;
		t.date = (u16)DX;
		long r = Fdatime(&t, (short)f->tos, (short)(AL & 1));
		if (!AL) {
			SET16(cpu.ecx, t.time);
			SET16(cpu.edx, t.date);
		}
		return result(r < 0 ? r : 0);
	}
	case 0x58:
		if (AL == 0) return result((long)strategy);
		if (AL == 1) { strategy = BX; return result(0); }
		if (AL == 2) { SETAL(0); set_carry(0); break; }
		return fail(1);
	case 0x59:
		SETAX((u32)lasterr);
		SET16(cpu.ebx, 0x0D05);
		SET16(cpu.ecx, 0x0200);
		set_carry(0);
		break;
	case 0x5A: {
		char *n = (char *)PTR(cpu.ds, DX);
		size_t l = strlen(n);
		if (l && n[l - 1] != '\\' && n[l - 1] != '/')
			n[l++] = '\\';
		sprintf(n + l, "%08lX.TMP", (unsigned long)hz200());
		return opened(Fcreate(path(cpu.ds, DX), (short)(CX & 0x27)), 2);
	}
	case 0x5C: return file(BX) ? result(0) : fail(6);
	case 0x60: {
		char *s = path(cpu.ds, SI), *o = (char *)PTR(cpu.es, DI), cwd[128] = "";
		int d = drive;
		if (s[0] && s[1] == ':') {
			d = (s[0] & 0xDF) - 'A';
			s += 2;
		}
		if (s[0] != '\\')
			(void)Dgetpath(cwd, (short)(d + 1));
		sprintf(o, "%c:%s%s%s", 'A' + d, cwd, s[0] == '\\' ? "" : "\\", s);
		for (; *o; o++)
			if (*o >= 'a' && *o <= 'z')
				*o = (char)(*o - 32);
		return result(0);
	}
	case 0x65: {
		u8 *b = PTR(cpu.es, DI);
		if (AL == 1) {
			memset(b, 0, 41);
			b[0] = 1;
			b[1] = 38;
			b[3] = 1;
			W16(LIN(cpu.es, DI + 5), 437);
			b[7 + 2] = '$'; b[7 + 7] = ','; b[7 + 9] = '.'; b[7 + 11] = '-'; b[7 + 13] = ':'; b[7 + 16] = 2;
			return result(0);
		}
		if (AL >= 0x20 && AL <= 0x22) {         /* to capitals */
			u8 *p = PTR(cpu.ds, DX);
			u32 n = AL == 0x21 ? CX : AL == 0x22 ? (u32)strlen((char *)p) : 1;
			if (AL == 0x20) {
				if (DL >= 'a' && DL <= 'z') SETL(cpu.edx, DL - 32);
			} else
				for (; n--; p++)
					if (*p >= 'a' && *p <= 'z') *p = (u8)(*p - 32);
			return result(0);
		}
		return fail(1);
	}
	case 0x66: SET16(cpu.ebx, 437); SET16(cpu.edx, 437); return result(0);
	case 0x67: {
		u32 n = BX;
		if (n <= jft_n())
			return result(0);
		if (n > 255) n = 255;
		u32 s = alloc(PARA(n), psp);
		if (!s)
			return fail(8);
		u8 *old = jft();
		memset(mem + s * 16, 0xFF, PARA(n) * 16);
		memcpy(mem + s * 16, old, jft_n());
		W16(psp * 16 + 0x32, (u16)n);
		W16(psp * 16 + 0x34, 0);
		W16(psp * 16 + 0x36, (u16)s);
		return result(0);
	}
	case 0x68: return file(BX) ? result(0) : fail(6);
	case 0x6C: {                                    /* extended open */
		char *p = path(cpu.ds, SI);
		int d = device(p);
		if (d)
			return (c = new_handle(-1, d, (int)BL)) < 0 ? fail(-c) : (SET16(cpu.ecx, 1), result(c));
		long h = Fopen(p, (short)(BL & 3));
		if (h >= 0) {
			if ((DL & 15) == 0) {
				(void)Fclose((short)h);
				return fail(0x50);
			}
			SET16(cpu.ecx, 1);
			if ((DL & 15) == 2) {
				(void)Fclose((short)h);
				h = Fcreate(p, (short)(CX & 0x27));
				SET16(cpu.ecx, 3);
			}
		} else if (DL & 0x10) {
			h = Fcreate(p, (short)(CX & 0x27));
			SET16(cpu.ecx, 2);
		}
		return opened(h, (int)BL);
	}
	default:
		return fail(1);
	}
	return DONE;
}

int dos_service(int n)
{
	switch (n) {
	case 0x20: return finish(0, 0, 0);
	case 0x21: return dos21();
	case 0x23: return finish(0, 1, 0);
	case 0x24: SETAL(3); return DONE;               /* critical error: fail the call */
	case 0x25: case 0x26: SETAX(0x0207); set_carry(1); return DONE;
	case 0x27: return finish(0, 3, PARA(DX));
	case 0x28: nap(); return DONE;
	case 0x2F:
		if (AX == 0x4300) {                     /* XMS */
			SETAL(0x80);
			return DONE;
		}
		if (AX == 0x4310) {
			cpu.es = ROM;
			SET16(cpu.ebx, STUBS + 4 * 0xF3);
			return DONE;
		}
		if (AX == 0x7A00 && ipx_there()) {
			SETAL(0xFF);
			cpu.es = ROM;
			SET16(cpu.edi, STUBS + 4 * 0xF6);
			return DONE;
		}
		if (AX == 0x1687) {                     /* DPMI 0.9, 32-bit programs too */
			SETAX(0);
			SET16(cpu.ebx, 1);
			SETL(cpu.ecx, 4);
			SET16(cpu.edx, 0x005A);
			SET16(cpu.esi, 0);
			cpu.es = ROM;
			SET16(cpu.edi, STUBS + 4 * 0xF5);
			return DONE;
		}
		if (AX == 0x1680) {                     /* "nothing to do" */
			nap();
			SETAL(0);
		} else if (AH == 0x15 && cd_service())
			;
		else if (AH == 0x15 || AH == 0x16 || AH == 0x11)
			SETAL(0);                       /* no CD, no Windows, no network */
		return DONE;
	}
	return DONE;                                    /* a vector nobody set: just returns */
}

void dos_quit(void)
{
	for (int i = 0; i < NSFT; i++)
		if (sft[i].used && sft[i].dev == D_FILE)
			(void)Fclose((short)sft[i].tos);
}

char *dos_env(void) { return (char *)mem + shell_psp * 16 + 256; }
size_t dos_env_size(void) { return 1024; }
/* DOSBox's loadfix: so many KB below the next program are taken, for programs that can't be at the very bottom. 0: free again */
void dos_low(u32 kb)
{
	static u32 seg;
	if (seg)
		W16((seg - 1) * 16 + 1, 0);
	seg = kb ? alloc(kb * 64, 8) : 0;
}
void dos_drive(int d) { (void)Dsetdrv((short)d); drive = d; }

int dos_run(const char *name, const char *args)
{
	static u8 t[130];
	size_t l = strlen(args);
	if (l > 125)
		l = 125;
	if (l && args[0] != ' ') {                      /* DOS's begins with the space */
		t[1] = ' ';
		memcpy(t + 2, args, l);
		l++;
	} else
		memcpy(t + 1, args, l);
	t[0] = (u8)l;
	return load(name, 0, 0, t, 0);
}

void dos_init(const char *prog, const char *tail, char **env)
{
	u32 a = FIRST * 16;
	drive = Dgetdrv();
	M8(a) = 'Z';
	W16(a + 1, 0);
	W16(a + 3, TOP - FIRST - 1);

	/* the list of lists: few look, and mostly for the first memory block */
	W16(DATA * 16 + 0x24, FIRST);
	M8(DATA * 16 + 0x26 + 0x20) = 26;
	M8(DATA * 16 + 0x26 + 0x21) = 26;

	/* the first program's parent, as COMMAND.COM: handles 0 to 4 */
	psp = 0;
	u32 shell = alloc(16 + 64, 8), e = shell * 16 + 256;
	static const int dev[5] = { D_CON, D_CON, D_CON, D_AUX, D_PRN };
	W16((shell - 1) * 16 + 1, (u16)shell);
	static const u8 none[2];
	make_psp(shell, 80, shell + 16, none, shell);
	for (int i = 0; i < 5; i++) {
		sft[i] = (struct sft){ 1, -1, dev[i], 2 };
		M8(shell * 16 + 0x18 + (u32)i) = (u8)i;
	}
	psp = shell_psp = shell;
	u32 room = 1024 - 140, n = 0;
	for (; env && *env; env++) {
		u32 l = (u32)strlen(*env) + 1;
		if (!strncmp(*env, "PATH=", 5) || !strncmp(*env, "COMSPEC=", 8) || !strncmp(*env, "ARGV=", 5) || n + l > room)
			continue;
		strcpy((char *)mem + e + n, *env);
		for (char *p = (char *)mem + e + n; *p && *p != '='; p++)
			if (*p >= 'a' && *p <= 'z')
				*p = (char)(*p - 32);
		n += l;
	}
	strcpy((char *)mem + e + n, "COMSPEC=C:\\COMMAND.COM");
	n += 23;
	if (snd_there()) {
		n += (u32)sprintf((char *)mem + e + n, "BLASTER=A220 I7 D1 H5%s T6", midi_card() == 0x330 ? " P330" : "") + 1;
	}
	if (gus_card()) {                       /* where its instruments are can come from TOS: ULTRADIR */
		u32 g = gus_card(), c = g >> 16 & 7, q = g >> 12 & 15;
		n += (u32)sprintf((char *)mem + e + n, "ULTRASND=%x,%u,%u,%u,%u", (unsigned)(g & 0xFFF), (unsigned)c, (unsigned)c, (unsigned)q, (unsigned)q) + 1;
		if (!getenv("ULTRADIR"))
			n += (u32)sprintf((char *)mem + e + n, "ULTRADIR=C:\\ULTRASND") + 1;
	}
	strcpy((char *)mem + e + n, "PATH=C:\\");
	set_dta(shell, 0x80);

	int r = shell_start(prog, tail);
	if (r == 1)
		return;
	if (r == 0)
		quit(0);
	r = dos_run(prog, tail);
	if (r) {
		trouble(r == 8 ? "%s needs more memory" : "can't load %s", prog);
		quit(255);
	}
}
