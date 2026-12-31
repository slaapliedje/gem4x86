/* Virtual 8086 mode for the DOS runner (dos/): private XBIOS calls, i386
 * kernels only. The runner owns 1 MB of memory that the DOS program sees as
 * its first megabyte; X_VM86 runs the program until something needs doing. */
#ifndef TOS_VM86_H
#define TOS_VM86_H

#define VM_NOPL 128
struct vm86 {
	unsigned int eax, ebx, ecx, edx, esi, edi, ebp, esp, eip;
	unsigned int eflags;            /* the program's idea of them: IF is virtual */
	unsigned int cs, ss, ds, es, fs, gs;
	unsigned int mem;               /* the megabyte, page-aligned */
	unsigned int pending;           /* an interrupt waits for IF */
	unsigned int addr;              /* VM_PAGE: what it touched */
	unsigned int vec;               /* VM_TRAP: which exception */
	unsigned int vga;               /* it sees the real card: A0000-BFFFF, ports 3B0-3DF */
	unsigned int pm;                /* protected mode: cs ... gs are selectors of X_VMLDT's table */
	unsigned int step;              /* pm: so many more instructions are watched for a POPF (v86.c) */
	unsigned int err;               /* VM_INSN, VM_TRAP, VM_PAGE: the exception's error code */
	/* The AdLib's ports (388-38B, 220-223, 228, 229) without coming back each time: programs read the
	 * status 41 times after every write, to wait. */
	unsigned int oplst;             /* the status, + 0x100: the kernel may answer with it */
	unsigned int oplreg;            /* the register chosen last, + 0x100 for the second half */
	unsigned int opln;              /* writes that wait in oplq, oldest first: port << 8 | value */
	unsigned int oplq[VM_NOPL];
	/* So too the timer's channel 0 (latching it, 43h, and reading it, 40h): programs that keep time read it
	 * ten thousand times a second. It counts from pitdiv down, from where it was when pithz was the time. */
	unsigned int pitdiv;            /* 0: the kernel leaves it alone */
	unsigned int pitcount, pithz;   /* counts since it was full, at pithz (hz_200) */
	unsigned int pithalf;           /* it goes down by two, twice (mode 3, as the BIOS leaves it) */
	unsigned int pitlatch, pitst;   /* bit 0: latched; bit 1: the high byte is next */
	/* and where the sound is: DMA channel 1's count (0Ch clears the flip-flop, 03h reads) and 22Eh */
	unsigned int dma1;              /* the count, + 0x10000: the kernel may answer with it */
	unsigned int dmaflip;
	unsigned int sb22e;             /* what 22Eh reads, + 0x100 when that changes nothing */
	/* The speed limiter (v86.c), in thousands of instructions a second, which is what DOSBox calls cycles. */
	unsigned int speed;             /* 0: as fast as it goes */
	unsigned int fastest;           /* about what that is, filled in by the kernel */
};

/* why it came back */
enum {
	VM_INSN = 1,                    /* an instruction at cs:eip to do for it: hlt, in, out ... */
	VM_TICK,                        /* the 200 Hz timer */
	VM_IRQ,                         /* pending was set and IF is on now */
	VM_PAGE,                        /* memory beyond the megabyte */
	VM_TRAP,                        /* an exception real mode doesn't have */
	VM_HWIRQ                        /* the UltraSound's interrupt came */
};

#define X_VM86    0x5601                /* (struct vm86 *): the reason, or -32 */
#define X_VMFONT  0x5602                /* (buf): the VGA BIOS's 8x8, 8x14 and 8x16 fonts, 9728 bytes; 0: none */
#define X_VMINPUT 0x5603                /* (op, buf), see below */
#define X_VMSCREEN 0x5604               /* (int[5]): address, width, height, bytes a line, bits a pixel */

#define X_VMVGA   0x5605                /* (op, buf), see below */
#define X_VMPORT  0x5606                /* (port | bytes << 16 | write << 24, value): one access, with the card */

#define X_VMLDT   0x5607                /* (n, low, high): descriptor n of the program's table, below VM_NLDT.
                                         * Always a ring 3 segment of code or data; 0, 0 empties it.
                                         * (-1): the program changes its table itself; the table's address */
#define VM_NLDT   1024

/* An UltraSound: (op, a, b, c). 0 is there one to have? base | irq << 12 | dma << 16 | its memory, 256 KB each, << 20;
 * 1 take it, a: the struct vm86 (its ports are open to the program from then on); 2 give it back; 3 a DMA transfer
 * from or to the program's megabyte: address, bytes less one, the controller's mode; 4 stop it;
 * 5 the words that are left, less one, + 0x10000 once it is through; 6 the interrupt is dealt with, the next one may come */
#define X_VMGUS   0x5608

/* X_VMVGA: 0 can a program have the card? copies the PC's first 1536 bytes, as its BIOS left them,
 * to buf; 1 take it (A0000-BFFFF are open to programs then); 2 give it back: TOS's mode is set again;
 * 3 a copy of its BIOS from C0000, up to 128 KB, to buf.
 *
 * X_VMINPUT: 0 give the keyboard and mouse back, 1 take them, 2 the next
 * byte of the keyboard (set 1, as a PC's port 60h) or -1, 3 the mouse's
 * motion since the last time: buf[0] dx, buf[1] dy, buf[2] buttons (1 left, 2 right),
 * 4 Ctrl+Alt+Del is to end us, also when we hang,
 * 5 which keys are down now, without taking them: buf[0..3], a bit for each of the ST's scan codes */

/* X_SCRLEND (XBIOS): (op, arg). A program that takes the whole screen says so,
 * whoever manages it (XGEM) keeps off it meanwhile. It comes back by itself when
 * the program ends.
 * 0 bit 0: somebody manages the screen; bit 1: it is lent
 * 1 take it, as it is; 1 when it is ours; arg 1: and the VDI in the kernel with it,
 *   if there is one, for this program's calls (what it opened before is another VDI's)
 * 2 give it back
 * 3 take it in 640x480 with 256 colours, and that VDI with it (for a program that
 *   draws on a 256-colour card itself)
 * 4 pass it on to process arg
 * 8 with 256 colours: arg is a colour, 0xNNRRGGBB, for register NN
 * Keys of a program with a screen of its own in XGEM (it reads the BIOS's, which XGEM does too):
 * 5 the oldest key if it is one with Ctrl and Alt, taken out; else 0
 * 6 the program that may see keys now is process arg (0: none of those of 7)
 * 7 the caller sees keys only when 6 says so */
#define X_SCRLEND 0x560A

/* (base): the running program's FS segment, for the Windows runner (win/): 4 GB from base on. The selector to load */
/* (v, p, bytes): the running program sees the memory at p, its own, at the address v too, until it ends; whole pages.
 * v is above the RAM, or in the window from 4 MB on (there p may be 0: the window's own memory, for one program at a time). 0, or an error. */
#define X_VMAP    0x5614
/* (v, ULONG p[4]), for the DOS runner: the 64 KB at v, its own, are four pages of 16 KB elsewhere in its memory, for it and
 * for its program; p 0: what was there. Expanded memory switches its pages this way. */
#define X_VMEMS   0x5619
#define VWIN      0x400000u             /* the window: TOS has nothing there, if there is RAM enough (sv.vwin_end) */
#define VWIN_END  0x800000u
/* (0, name, ULONG[2]): the named memory's address and size, 0 if there is none; (1, name, address, size): this memory, the
 * running program's and open to all, has a name until the program ends */
#define X_WINSHARE 0x5615
/* Another Windows program's memory: (0 read | 1 write, pid, its address, here, bytes), for its parent and itself; (2, 0, address):
 * the running program tells where it keeps what a debugger asks of it; (3, pid): that address, 0 if it hasn't yet;
 * (4, 0, address): its own faults come there, with struct regs' values from vec on below the stack (arch/pc/cpu.c) */
#define X_WINPROC 0x5616
#define X_WINFS   0x5613
/* X_SCALE (XBIOS), for the ST's low resolution: (0): the address of a picture of 320 x 200, 16 bits a pixel and 640 bytes
 * a line, in the card's memory, for the caller to write to, or 0. (1, screen, pitch, y, h): lines y to y+h-1 of it, twice
 * as wide and as high, on the screen of 640 x 400 at that address; 1, or 0 having drawn nothing. */
#define X_SCALE 0x5617

#endif
