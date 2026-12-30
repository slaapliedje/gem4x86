/* dos/vga.c: a VGA in software, where the runner has no card to use. */
#ifndef VGA_H
#define VGA_H
extern int soft_vga;                    /* set by a processor that routes A0000 as vga_planar says; 0 on the PC */
extern int vga_planar;                  /* A0000-AFFFF go through vga_rd and vga_wr, not to memory */
extern unsigned int (*vga_clock)(void); /* microseconds, for 3DAh; 0: from the 200 Hz timer */
int vga_on(void);                       /* a graphics mode of ours is set */
void vga_off(void);
unsigned int vga_rd(unsigned int off);  /* a byte at A0000 + off */
void vga_wr(unsigned int off, unsigned int v);
int vga_in(unsigned int port, unsigned int *v); /* a byte; 0: not a port of ours */
int vga_out(unsigned int port, unsigned int v);
int vga_video(void);                    /* INT 10h; 0: the runner's own does it */
void vga_draw(const int *scr);          /* TOS's screen: address, width, height, bytes a line, bits a pixel */
#endif
