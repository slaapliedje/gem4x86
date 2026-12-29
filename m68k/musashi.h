/* Musashi's configuration for the 68k runner (MUSASHI_CNF), and the memory
 * functions it calls, inline: a 68k address is the same address here, its
 * contents big-endian. Below 64 KB lie the program's own vectors and system
 * variables (run68k.c's low[]), and from io_base up its I/O registers. */
#ifndef RUN68K_MUSASHI_H
#define RUN68K_MUSASHI_H

#define M68K_OPT_OFF 0
#define M68K_OPT_ON 1
#define M68K_OPT_SPECIFY_HANDLER 2

#define M68K_COMPILE_FOR_MAME       M68K_OPT_OFF
#define M68K_EMULATE_010            M68K_OPT_ON
#define M68K_EMULATE_EC020          M68K_OPT_ON
#define M68K_EMULATE_020            M68K_OPT_ON
#define M68K_EMULATE_030            M68K_OPT_ON
#define M68K_EMULATE_040            M68K_OPT_ON
#define M68K_SEPARATE_READS         M68K_OPT_OFF
#define M68K_SIMULATE_PD_WRITES     M68K_OPT_OFF
#define M68K_EMULATE_INT_ACK        M68K_OPT_ON
#define M68K_EMULATE_BKPT_ACK       M68K_OPT_OFF
#define M68K_EMULATE_TRACE          M68K_OPT_OFF
#define M68K_EMULATE_RESET          M68K_OPT_OFF
#define M68K_CMPILD_HAS_CALLBACK    M68K_OPT_OFF
#define M68K_RTE_HAS_CALLBACK       M68K_OPT_OFF
#define M68K_TAS_HAS_CALLBACK       M68K_OPT_OFF
#define M68K_ILLG_HAS_CALLBACK      M68K_OPT_SPECIFY_HANDLER
#define M68K_ILLG_CALLBACK(opcode)  escape68(opcode)
#define M68K_TRAP_HAS_CALLBACK      M68K_OPT_OFF
#define M68K_EMULATE_FC             M68K_OPT_OFF
#define M68K_MONITOR_PC             M68K_OPT_OFF
#define M68K_INSTRUCTION_HOOK       M68K_OPT_OFF
#define M68K_EMULATE_PREFETCH       M68K_OPT_OFF
#define M68K_EMULATE_ADDRESS_ERROR  M68K_OPT_OFF
#define M68K_SAVE_ADDRESS_REGS                      /* what a bus error puts back (musashi's branch tosx86) */
#define M68K_LOG_ENABLE             M68K_OPT_OFF
#define M68K_LOG_1010_1111          M68K_OPT_OFF
#define M68K_LOG_TRAP               M68K_OPT_OFF
#define M68K_EMULATE_PMMU           M68K_OPT_OFF
#define M68K_USE_64_BIT             M68K_OPT_ON

int escape68(int opcode);

/* fpu.c (a hook on the checkout's tosx86 branch) */
#define M68K_FPU_EXTRA(op, dst, src, fpcr) m68k_fpu_extra(op, dst, src, fpcr)
#define M68K_FPU_EXTRA_DECL int m68k_fpu_extra(unsigned, floatx80 *, const floatx80 *, unsigned)

#define LOWTOP 0x100000u                /* below it: slow_read, slow_write. */
#define LOWMIN 0x10000u                 /* (TOS keeps its own data from 0x800 on: some programs look there, some put things there) */
extern unsigned int io_base;
unsigned int slow_read(unsigned int a, int size);
void slow_write(unsigned int a, unsigned int v, int size);

typedef struct { unsigned short v; } __attribute__((packed, may_alias)) u16p;
typedef struct { unsigned int v; } __attribute__((packed, may_alias)) u32p;
#define SLOW(a) __builtin_expect((a) - LOWTOP >= io_base - LOWTOP, 0)

static inline unsigned int m68k_read_memory_8(unsigned int a)
{
	return SLOW(a) ? slow_read(a, 1) : *(unsigned char *)a;
}
static inline unsigned int m68k_read_memory_16(unsigned int a)
{
	return SLOW(a) ? slow_read(a, 2) : __builtin_bswap16(((u16p *)a)->v);
}
static inline unsigned int m68k_read_memory_32(unsigned int a)
{
	return SLOW(a) ? slow_read(a, 4) : __builtin_bswap32(((u32p *)a)->v);
}
static inline void m68k_write_memory_8(unsigned int a, unsigned int v)
{
	if (SLOW(a)) slow_write(a, v, 1); else *(unsigned char *)a = (unsigned char)v;
}
static inline void m68k_write_memory_16(unsigned int a, unsigned int v)
{
	if (SLOW(a)) slow_write(a, v, 2); else ((u16p *)a)->v = __builtin_bswap16((unsigned short)v);
}
static inline void m68k_write_memory_32(unsigned int a, unsigned int v)
{
	if (SLOW(a)) slow_write(a, v, 4); else ((u32p *)a)->v = __builtin_bswap32(v);
}

#endif
