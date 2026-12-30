/* XBIOS X_GLIDE: a 3dfx card for a program that drives it itself (Glide; ~/dev/glide-tosx86). The program
 * has borrowed the screen first (X_SCRLEND 1, tos/fb.h); the card is taken back when it ends. */
#ifndef TOS_GLIDE_H
#define TOS_GLIDE_H
#define X_GLIDE 0x560C                  /* (op, a, b) */
struct glide_card {
	LONG size;                      /* of this, filled in by the caller */
	ULONG id;                       /* device << 16 | vendor */
	ULONG where;                    /* bus << 8 | device << 3 | function */
	ULONG regs, regs_len;           /* both open to programs from now on */
	ULONG mem, mem_len;
	ULONG io;                       /* the ports, 256 */
};
/* op 0 (struct glide_card *): take the card: 1, or 0
 *    1 (port | bytes << 16 | write << 24, value): one access to the card's ports, the VGA's, or its PCI configuration
 *    2: give it back: the screen has its mode again
 *    3: bit 0: does somebody have it? The rest counts how often it was taken: the mode was set again since then
 *    4: is there a card? Its id as above, or 0; anybody may ask */
#endif
