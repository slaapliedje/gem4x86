/*
 * x86jit.c: the recompiler's front end, with a back end in C (dos4v4's PLAN.md, step 3b). Included by cpu86.c when
 * CPU86_JIT is defined, so it works on cpu86's own state and helpers.
 *
 * x86 code is decoded once into blocks of instruction records (struct jins), kept in a cache on their linear address;
 * running a block calls each record's handler, which does what exec1 does for that instruction without fetching or
 * decoding it again. What the decoder doesn't know yet is a record that lets exec1 do the instruction (jx_interp).
 * The 68080 back end (jit68k.c, later) turns the same records into 68080 code; this one is its reference and lets the
 * front end be checked on any host: cpu86-trace must give the same hashes with and without it.
 *
 * Real mode only, for now (not protected mode, not flat real mode). A block ends at a jump, call, return or LOOP, at an
 * instruction left to exec1, or after JB_MAX instructions.
 *
 * Code that is written over: the 256-byte lines that hold translated code are marked in jline; a store to one throws
 * the whole cache away (finer later), and the block running stops after that instruction. The runner writes the
 * program's memory too (files read, EXEC, XMS), which cpu86 doesn't see: so, for now, the cache is also emptied each
 * time cpu86_run is entered.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef CPU86_JIT_HERE                   /* only inside cpu86.c: built by itself (a build of all of dos/), it is empty */

#define JB_MAX 64                       /* instructions in a block */
#define JH 4096                         /* hash buckets */
#define JN 65536                        /* instruction records in the cache */
#define JBLK 8192                       /* blocks in the cache */

struct jins;
typedef void (*jfn)(const struct jins *);
struct jins {
	jfn fn;
	u32 imm, disp;
	u8 len, op, n, asz, seg, mod, reg, rm, base, idx, scale;
};
struct jblock {
	u32 lin;
	struct jblock *next;
	u32 first, count;
	u32 span;                       /* bytes from its start to the end of what it read */
};

static struct jins jcode[JN];
static struct jblock jblk[JBLK], *jhash[JH];
static u32 jcode_n, jblk_n;
static int jit_on = 1, jstop;
static unsigned long jstat[4];          /* blocks made, records made, instructions by records, by exec1 from records */

void cpu86_jit(int on) { jit_on = on; }
void cpu86_jit_stats(unsigned long *s) { memcpy(s, jstat, sizeof jstat); }

static void jit_flush(void)
{
	memset(jhash, 0, sizeof jhash);
	memset(jline, 0, sizeof jline);
	jcode_n = jblk_n = 0;
	jstop = 1;
}

static COLD void jit_wrote(void) { jit_flush(); }

/* ---- running records: each as exec1 does it ---------------------------------------------------------------- */

/* the operand's address, as decode() makes it, from what the decoder kept */
static inline void jmodrm(const struct jins *j)
{
	mreg = j->reg;
	mrm = j->rm;
	if (j->mod == 3) {
		misreg = 1;
		return;
	}
	misreg = 0;
	u32 a;
	if (j->asz == 2) {
		switch (j->rm) {
		case 0: a = R[EBX] + R[ESI]; break;
		case 1: a = R[EBX] + R[EDI]; break;
		case 2: a = R[EBP] + R[ESI]; break;
		case 3: a = R[EBP] + R[EDI]; break;
		case 4: a = R[ESI]; break;
		case 5: a = R[EDI]; break;
		case 6: a = j->mod == 0 ? 0 : R[EBP]; break;
		default: a = R[EBX]; break;
		}
		a = (a + j->disp) & 0xFFFF;
	} else {
		a = j->disp;
		if (j->base < 8)
			a += R[j->base];
		if (j->idx < 8)
			a += R[j->idx] << j->scale;
	}
	moff = a;
	mseg = j->seg;
}

static void jx_interp(const struct jins *j)     /* always a block's last */
{
	(void)j;
	ip = ip0;
	jstat[3]++;
	exec1();
}

static void jx_alu_rm(const struct jins *j)   /* 00-3B: op r/m,r and r,r/m */
{
	u32 a = j->op >> 3, r;
	int n = j->op & 1 ? j->n : 1;
	jmodrm(j);
	if (j->op & 2) {
		r = alu(a, getreg(mreg, n), getrm(n), n);
		if (a != 7)
			setreg(mreg, n, r);
	} else {
		r = alu(a, getrm(n), getreg(mreg, n), n);
		if (a != 7)
			setrm(n, r);
	}
}

static void jx_alu_acc(const struct jins *j)  /* 04-3D: op AL/AX/EAX,imm */
{
	u32 a = j->op >> 3;
	int n = j->op & 1 ? j->n : 1;
	u32 r = alu(a, R[EAX], j->imm, n);
	if (a != 7)
		setreg(EAX, n, r);
}

static void jx_grp1(const struct jins *j)     /* 80-83 */
{
	int n = j->op & 1 ? j->n : 1;
	jmodrm(j);
	u32 r = alu(mreg, getrm(n), j->imm, n);
	if (mreg != 7)
		setrm(n, r);
}

static void jx_test_rm(const struct jins *j)  /* 84, 85 */
{
	int n = j->op & 1 ? j->n : 1;
	jmodrm(j);
	(void)alu(4, getrm(n), getreg(mreg, n), n);
}

static void jx_test_acc(const struct jins *j) /* A8, A9 */
{
	(void)alu(4, R[EAX], j->imm, j->op & 1 ? j->n : 1);
}

static void jx_incdec(const struct jins *j)   /* 40-4F */
{
	u32 r = j->op & 7;
	setreg(r, j->n, incdec(R[r], j->n, j->op >= 0x48));
}

static void jx_push(const struct jins *j) { push(R[j->op & 7], j->n); }
static void jx_pop(const struct jins *j) { u32 v = pop(j->n); setreg(j->op & 7, j->n, v); }

static void jx_mov_rm(const struct jins *j)   /* 88-8B */
{
	int n = j->op & 1 ? j->n : 1;
	jmodrm(j);
	if (j->op & 2)
		setreg(mreg, n, getrm(n));
	else
		setrm(n, getreg(mreg, n));
}

static void jx_mov_rm_imm(const struct jins *j)       /* C6, C7 */
{
	jmodrm(j);
	setrm(j->op & 1 ? j->n : 1, j->imm);
}

static void jx_mov_r_imm(const struct jins *j)        /* B0-BF */
{
	if (j->op < 0xB8)
		setreg(j->op & 7, 1, j->imm);
	else
		setreg(j->op & 7, j->n, j->imm);
}

static void jx_lea(const struct jins *j)      /* 8D, memory only */
{
	jmodrm(j);
	setreg(mreg, j->n, moff);
}

static void jx_nop(const struct jins *j) { (void)j; }

static void jx_xchg_acc(const struct jins *j) /* 91-97 */
{
	u32 r = j->op & 7, v = getreg(r, j->n);
	setreg(r, j->n, R[EAX]);
	setreg(EAX, j->n, v);
}

static void jx_shift(const struct jins *j)    /* C0, C1, D0-D3 */
{
	int k = j->op & 1 ? j->n : 1;
	jmodrm(j);
	u32 c = j->op < 0xD0 ? j->imm : j->op < 0xD2 ? 1 : R[ECX] & 0xFF;
	setrm(k, shift(mreg, getrm(k), c, k));
}

static void jx_jcc(const struct jins *j)      /* 70-7F, 0F 80-8F */
{
	if (cond(j->op))
		jump_near((s32)j->imm);
}

static void jx_jmp(const struct jins *j) { jump_near((s32)j->imm); }     /* E9, EB */

static void jx_call(const struct jins *j)     /* E8 */
{
	push(ip, j->n);
	jump_near((s32)j->imm);
}

static void jx_ret(const struct jins *j)      /* C2, C3 */
{
	ip = pop(j->n);
	add_sp(j->imm);
}

static void jx_loop(const struct jins *j)     /* E0-E3 */
{
	if (j->op == 0xE3) {
		if (!areg(ECX))
			jump_near((s32)j->imm);
		return;
	}
	set_areg(ECX, areg(ECX) - 1);
	if (areg(ECX) && (j->op == 0xE2 || (j->op == 0xE1) == (int)gZF()))
		jump_near((s32)j->imm);
}

/* ---- the decoder ------------------------------------------------------------------------------------------- */

static u32 jd_ip, jd_end;               /* where it reads, and the first offset it may not */
static int jd_bad;                      /* it read past the segment's limit or off its page */

static u32 jd8(void)
{
	if (jd_ip >= jd_end) {
		jd_bad = 1;
		return 0;
	}
	u32 a = sbase[CS] + jd_ip++;
	return *at(a);
}
static u32 jd16(void) { u32 v = jd8(); return v | jd8() << 8; }
static u32 jd32(void) { u32 v = jd16(); return v | jd16() << 16; }
static u32 jdn(int n) { return n == 1 ? jd8() : n == 2 ? jd16() : jd32(); }

static void jd_modrm(struct jins *j, int asz, int segov)
{
	u32 m = jd8(), mod = m >> 6;
	j->mod = (u8)mod;
	j->reg = m >> 3 & 7;
	j->rm = m & 7;
	j->base = j->idx = 8;
	j->scale = 0;
	j->disp = 0;
	if (mod == 3)
		return;
	int s = DS;
	if (asz == 2) {
		if (j->rm == 2 || j->rm == 3 || (j->rm == 6 && mod != 0))
			s = SS;
		if (j->rm == 6 && mod == 0)
			j->disp = jd16();
		if (mod == 1)
			j->disp = (u32)(s32)(s8)jd8();
		else if (mod == 2)
			j->disp = jd16();
	} else {
		if (j->rm == 4) {
			u32 sib = jd8(), idx = sib >> 3 & 7, base = sib & 7;
			if (idx != 4) {
				j->idx = (u8)idx;
				j->scale = (u8)(sib >> 6);
			}
			if (base == 5 && mod == 0)
				j->disp = jd32();
			else {
				j->base = (u8)base;
				if (base == ESP || base == EBP)
					s = SS;
			}
		} else if (j->rm == 5 && mod == 0)
			j->disp = jd32();
		else {
			j->base = j->rm;
			if (j->rm == EBP)
				s = SS;
		}
		if (mod == 1)
			j->disp += (u32)(s32)(s8)jd8();
		else if (mod == 2)
			j->disp += jd32();
	}
	j->seg = (u8)(segov >= 0 ? segov : s);
}

/* one instruction at jd_ip; returns 1 if it ends the block */
static int jd_one(struct jins *j)
{
	u32 start = jd_ip, op;
	int n = 2, asz = 2, segov = -1, end = 0;
	memset(j, 0, sizeof *j);
	for (;;) {
		op = jd8();
		if (jd_bad)
			break;
		switch (op) {
		case 0x26: segov = ES; continue;
		case 0x2E: segov = CS; continue;
		case 0x36: segov = SS; continue;
		case 0x3E: segov = DS; continue;
		case 0x64: segov = FS; continue;
		case 0x65: segov = GS; continue;
		case 0x66: n = 4; continue;
		case 0x67: asz = 4; continue;
		case 0xF0: continue;
		case 0xF2: case 0xF3: op = 0x100; break;        /* REP: exec1's */
		default: break;
		}
		break;
	}
	j->op = (u8)op;
	j->n = (u8)n;
	j->asz = (u8)asz;
	j->fn = jx_interp;
	if (jd_bad || op == 0x100)
		goto interp;
	if (op < 0x40 && (op & 7) < 6) {
		if ((op & 7) < 4) {
			jd_modrm(j, asz, segov);
			j->fn = jx_alu_rm;
		} else {
			j->imm = jdn(op & 1 ? n : 1);
			j->fn = jx_alu_acc;
		}
	} else if (op >= 0x40 && op < 0x50)
		j->fn = jx_incdec;
	else if (op >= 0x50 && op < 0x58)
		j->fn = jx_push;
	else if (op >= 0x58 && op < 0x60)
		j->fn = jx_pop;
	else if (op >= 0x70 && op < 0x80) {
		j->imm = (u32)(s32)(s8)jd8();
		j->fn = jx_jcc;
		end = 1;
	} else if (op >= 0x80 && op <= 0x83 && op != 0x82) {
		jd_modrm(j, asz, segov);
		j->imm = op == 0x81 ? jdn(n) : op == 0x83 ? (u32)(s32)(s8)jd8() : jd8();
		j->fn = jx_grp1;
	} else if (op == 0x84 || op == 0x85) {
		jd_modrm(j, asz, segov);
		j->fn = jx_test_rm;
	} else if (op >= 0x88 && op <= 0x8B) {
		jd_modrm(j, asz, segov);
		j->fn = jx_mov_rm;
	} else if (op == 0x8D) {
		jd_modrm(j, asz, segov);
		if (j->mod == 3)
			goto interp;            /* #UD: exec1's */
		j->fn = jx_lea;
	} else if (op == 0x90)
		j->fn = jx_nop;
	else if (op >= 0x91 && op <= 0x97)
		j->fn = jx_xchg_acc;
	else if (op == 0xA8 || op == 0xA9) {
		j->imm = jdn(op & 1 ? n : 1);
		j->fn = jx_test_acc;
	} else if (op >= 0xB0 && op <= 0xBF) {
		j->imm = jdn(op < 0xB8 ? 1 : n);
		j->fn = jx_mov_r_imm;
	} else if (op == 0xC0 || op == 0xC1 || (op >= 0xD0 && op <= 0xD3)) {
		jd_modrm(j, asz, segov);
		if (op < 0xD0)
			j->imm = jd8();
		j->fn = jx_shift;
	} else if (op == 0xC6 || op == 0xC7) {
		jd_modrm(j, asz, segov);
		if (j->reg != 0)
			goto interp;
		j->imm = jdn(op & 1 ? n : 1);
		j->fn = jx_mov_rm_imm;
	} else if (op == 0xC2 || op == 0xC3) {
		j->imm = op == 0xC2 ? jd16() : 0;
		j->fn = jx_ret;
		end = 1;
	} else if (op == 0xE8 || op == 0xE9) {
		j->imm = n == 2 ? (u32)(s32)(s16)jd16() : jd32();
		j->fn = op == 0xE8 ? jx_call : jx_jmp;
		end = 1;
	} else if (op == 0xEB) {
		j->imm = (u32)(s32)(s8)jd8();
		j->fn = jx_jmp;
		end = 1;
	} else if (op >= 0xE0 && op <= 0xE3) {
		j->imm = (u32)(s32)(s8)jd8();
		j->fn = jx_loop;
		end = 1;
	} else if (op == 0x0F) {
		u32 op2 = jd8();
		if (op2 >= 0x80 && op2 <= 0x8F) {
			j->op = (u8)op2;        /* cond() takes the low 4 bits */
			j->imm = n == 2 ? (u32)(s32)(s16)jd16() : jd32();
			j->fn = jx_jcc;
			end = 1;
		} else
			goto interp;
	} else
		goto interp;
	if (jd_bad)
		goto interp;
	j->len = (u8)(jd_ip - start);
	return end;
interp:
	/* exec1 does it, and the block ends there */
	j->fn = jx_interp;
	j->len = 0;
	jd_ip = start;
	return -1;
}

static COLD struct jblock *jit_make(u32 lin)
{
	if (jblk_n >= JBLK || jcode_n + JB_MAX > JN)
		jit_flush();
	jstop = 0;
	struct jblock *b = &jblk[jblk_n++];
	b->lin = lin;
	b->first = jcode_n;
	b->count = 0;
	jd_ip = ip;
	jd_end = slim[CS] + 1;                  /* (a real-mode segment: at most 10000h) */
	if (jd_end > ((lin | 0xFFF) + 1 - sbase[CS]))
		jd_end = (lin | 0xFFF) + 1 - sbase[CS];    /* this page only: the next may be mapped elsewhere */
	jd_bad = 0;
	u32 lo = lin, hi = lin;
	for (int k = 0; k < JB_MAX; k++) {
		struct jins *j = &jcode[jcode_n];
		jd_bad = 0;
		int e = jd_one(j);
		if (e < 0) {                            /* for exec1: the block's last */
			jcode_n++;
			b->count++;
			hi = sbase[CS] + jd_ip + 16;    /* (what exec1 may read) */
			break;
		}
		jcode_n++;
		b->count++;
		hi = sbase[CS] + jd_ip;
		if (e)
			break;
	}
	b->span = hi - lin;
	for (u32 l = lo >> 8; l <= (hi - 1) >> 8 && l < sizeof jline; l++)
		jline[l] = 1;
	u32 h = (lin ^ lin >> 12) & (JH - 1);
	b->next = jhash[h];
	jhash[h] = b;
	jstat[0]++;
	jstat[1] += b->count;
	return b;
}

/* one block at CS:IP (real mode): found or made, and run */
static void jit_block(void)
{
	u32 lin = sbase[CS] + ip;
	u32 h = (lin ^ lin >> 12) & (JH - 1);
	struct jblock *b = jhash[h];
	while (b && b->lin != lin)
		b = b->next;
	if (b && ip + b->span > slim[CS] + 1)   /* the same code through another CS, too near its end */
		b = NULL;
	if (!b) {
		if (lin >= 0xA0000u || !pg[lin >> 12]) {    /* the card's memory, the ROM, above: not kept */
			if (++check >= CHECK) {
				check = 0;
				timing();
			}
			ins_tick++;
			exec1();
			return;
		}
		b = jit_make(lin);
	}
	jstop = 0;
	const struct jins *j = &jcode[b->first], *e = j + b->count;
	for (; j < e; j++) {
		if (++check >= CHECK) {
			check = 0;
			timing();
		}
		ins_tick++;
		ip0 = ip;
		sp0 = R[ESP];
		msz = j->n;
		asz = j->asz;
		segov = -1;
		rep = 0;
		ip += j->len;
		jstat[2]++;
		j->fn(j);
		if (jstop)
			return;
	}
}
#endif
