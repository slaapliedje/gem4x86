/* The DOS runner: what its parts share. */
#ifndef RUNDOS_H
#define RUNDOS_H

#include <stddef.h>
#include <tos/vm86.h>
#include "vga.h"
#include "le.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

extern struct vm86 cpu;
extern u8 *mem;                         /* the program's first megabyte */


#define LIN(s, o)  (((((u32)(s) & 0xFFFF) << 4) + ((u32)(o) & 0xFFFF)) & 0xFFFFF)
#define PTR(s, o)  (mem + LIN(s, o))
#define M8(a)      (mem[a])
/* the program's words and longs, little-endian (le.h) */
#define R16(a)     rd16(mem + (a))
#define R32(a)     rd32(mem + (a))
#define W16(a, v)  wr16(mem + (a), (v))
#define W32(a, v)  wr32(mem + (a), (v))

/* registers */
#define AX (cpu.eax & 0xFFFF)
#define BX (cpu.ebx & 0xFFFF)
#define CX (cpu.ecx & 0xFFFF)
#define DX (cpu.edx & 0xFFFF)
#define SI (cpu.esi & 0xFFFF)
#define DI (cpu.edi & 0xFFFF)
#define BP (cpu.ebp & 0xFFFF)
#define SP (cpu.esp & 0xFFFF)
#define AL (cpu.eax & 0xFF)
#define AH (cpu.eax >> 8 & 0xFF)
#define BL (cpu.ebx & 0xFF)
#define BH (cpu.ebx >> 8 & 0xFF)
#define CL (cpu.ecx & 0xFF)
#define CH (cpu.ecx >> 8 & 0xFF)
#define DL (cpu.edx & 0xFF)
#define DH (cpu.edx >> 8 & 0xFF)
#define SET16(r, v) ((r) = ((r) & 0xFFFF0000u) | ((u32)(v) & 0xFFFF))
#define SETL(r, v)  ((r) = ((r) & 0xFFFFFF00u) | ((u32)(v) & 0xFF))
#define SETH(r, v)  ((r) = ((r) & 0xFFFF00FFu) | ((u32)(v) & 0xFF) << 8)
#define SETAX(v) SET16(cpu.eax, v)
#define SETAL(v) SETL(cpu.eax, v)

#define FL_C 1u
#define FL_Z 0x40u
#define FL_I 0x200u

/* A service runs at a hlt in the ROM. What it does to the flags has to go
 * into the copy its iret will load. */
#define RET_FLAGS R16(LIN(cpu.ss, SP + 4))
#define SET_RET_FLAGS(v) W16(LIN(cpu.ss, SP + 4), (v))
static inline void set_carry(int on) { SET_RET_FLAGS((u16)(on ? RET_FLAGS | FL_C : RET_FLAGS & ~FL_C)); }
static inline void set_zero(int on) { SET_RET_FLAGS((u16)(on ? RET_FLAGS | FL_Z : RET_FLAGS & ~FL_Z)); }

#define ROM     0xF000
#define STUBS   0xE000                  /* four bytes for each interrupt */

/* a service: done, or run it again after the next interrupt (it waits) */
enum { DONE, AGAIN, STAY };             /* STAY: it has set cs:ip itself */

/* rundos.c */
void irq_raise(int n);                  /* 0 timer, 1 keyboard, 7 Sound Blaster */
void nap(void);
void step(void);                        /* run the program until something is to be done, and do that */
void rpush(u32 v);                      /* a word on the real-mode stack */
_Noreturn void top_level(void);         /* give up all nested runs and go on with cpu */
/* INT 10h of the card's own BIOS, now; the program's registers are not touched */
void call_bios(u32 ax, u32 bx, u32 cx, u32 dx);
extern u32 bios10;                      /* its address, segment << 16 | offset */
void quit(int code);
void trouble(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
u32 hz200(void);

/* pcbios.c */
void bios_init(void);
int bios_service(int n);
extern int flat_real;                   /* the program makes itself segments of 4 GB (cpu86_flat) */
extern int in_bios;                     /* call_bios is running */
void bios_fonts(void);                  /* after screen_init */
int bios_irq(u32 raised);               /* the one that may come now, or -1 */
void bios_irq_taken(int n);
int mouse_waits(void);                  /* the program's mouse handler has something to hear */
void mouse_tell(void);
int mouse_cell(void);                   /* where its block is on the screen, or -1 */
void bios_tick(void);                   /* at every VM_TICK */
u32 port_in(u32 port, int size);
void port_out(u32 port, u32 v, int size);
void tty(u8 c);                         /* INT 10h's teletype, on page 0 */
int key_get(int take);                  /* the BIOS buffer: ascii | scan << 8, or -1 */
extern int console;                     /* output still goes to the TOS console */
void go_full(void);                     /* the DOS screen, from now on */
void mouse_mode(int m);                 /* the program has set this video mode */
int mouse_shown(int *x, int *y);        /* the pointer is shown, there */

/* screen.c */
void screen_init(void);
void screen_open(void);                 /* the DOS screen comes up */
void pit_before(void);
void flip_after(void);
void screen_close(void);
void screen_managed(void);
void screen_vector(void);
void screen_wait(void);
void screen_trouble(const char *s);
void screen_draw(void);
extern int hw;                          /* the program has the real card */
int hw_can(void);                       /* or could have it */
void mouse_draw(int show, int x, int y);        /* in hardware modes */
extern u16 mouse_shape[32];
extern int mouse_hx, mouse_hy;
extern u8 fonts[9728];

/* sound.c, opl.c */
void snd_open(void);
void snd_close(void);
int snd_there(void);
void snd_tick(void);
struct dmach { u16 addr, count, addr0, count0; u8 page, mode, masked; };
int gus_wanted(void);                  /* gus.c */
void gus_open(void);
int voodoo_in(u32 p, int size, u32 *v);         /* voodoo.c: a 3dfx card's ports; 0: not one of them */
int voodoo_out(u32 p, u32 v, int size);
int cd_service(void);                   /* cdrom.c: INT 2Fh, AH = 15h; 0: there is no CD drive */
void cd_tick(u32 rate);                 /* reads ahead */
void cd_sample(int *left, int *right);
u32 gus_card(void);
long fm_ask(long op, long port, long v); /* a real FM chip: 101 its port, 102 write, 103 status */
u32 midi_card(void);                /* a MIDI port (MPU-401) programs reach: 330h, or 0 */
int gus_channel(void);
void gus_dma(const struct dmach *d, int start);
long gus_left(void);
void gus_irq(void);
void gus_eoi(u32 done);
void snd_before(void);
void snd_after(void);
int snd_in(u32 p, u32 *v);
int snd_out(u32 p, u32 v);
void snd_irq(int n);                     /* the Sound Blaster's interrupt */
void snd_speaker(int port61, u32 divisor);
void snd_beep(int hz);
void opl_init(u32 rate);
void opl_write(u32 r, u32 x);
void opl_sample(int *left, int *right);

/* shell.c: batch files */
int shell_start(const char *name, const char *args);
int shell_more(void);
extern int shell_on, shell_quiet;
extern u32 shell_level;
char *dos_env(void);                    /* the environment of the shell's programs */
size_t dos_env_size(void);
int dos_run(const char *name, const char *args);        /* a DOS error, or 0: it is in cpu */
void dos_drive(int d);
void dos_low(u32 kb);
void speed_set(const char *s);          /* DOSBox's cycles=: "auto", "max", "fixed 4000", "4000" */
void speed_key(int up);
void speed_keep(const char *s);         /* the same, and speed_set doesn't change it any more */
int speed_kept(char *b, size_t n);

/* pad.c: the joystick's hat and further buttons as keys; what a game remembers */
void pad_init(const char *prog, int stick);
int pad_next(int ctrl);
void pad_close(void);
int bios_stick(void);
int bios_ends(int k);                   /* a byte from the keyboard: was that Ctrl-Alt-Del? */

/* ipx.c: the network of DOS games */
int ipx_there(void);
void ipx_tick(void);
void ipx_service(void);
int ipx_waits(void);
void ipx_tell(void);
void ipx_told(void);
int ipx_command(const char *s);
void ipx_close(void);
void ipx_invited(const char *s);

/* mem.c: XMS and EMS */
void mem_init(void);
void xms_service(void);
int ems_service(void);

/* dpmi.c: protected mode */
int dpmi_small(void);
long mem_most(void);                    /* mem.c: TOS's memory: the largest piece, a piece of it, one back */
long mem_take(long n);
void mem_give(void *p);
u8 *linear(u32 a);                      /* where a program's address is for us */
void dpmi_enter(void);
void dpmi_end(void);
int dpmi_active(void);
void dpmi_instruction(void);
void dpmi_exception(u32 n);
int dpmi_real_hlt(void);
void dpmi_watch(void);
int dpmi_depth(void);
int dpmi_irq(int n);
void dpmi_call(u32 cs, u32 ip, u32 ax, u32 es, u32 si); /* a far call in real mode, interrupts off */
void dpmi_far(u32 cs, u32 ip, u32 ax, u32 bx, u32 cx, u32 dx, u32 si, u32 di);

/* dos.c */
u32 dos_psp(void);
u32 dos_alloc(u32 paras, u32 *most);    /* a segment, or 0 */
void dos_free(u32 seg);
int dos_resize(u32 seg, u32 paras, u32 *most);
_Noreturn void dos_exit(u32 code);      /* the running program ends */
void dos_init(const char *prog, const char *tail, char **env);
int dos_service(int n);
void dos_quit(void);

#endif
