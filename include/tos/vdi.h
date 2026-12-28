/* The VDI and AES as the kernel sees them: both are XGEM's, which takes trap 2. */
#ifndef TOS_VDI_H
#define TOS_VDI_H

#include <tos/types.h>

/* Set up the VDI's screen device on the framebuffer. Called once at boot, when
 * there is a framebuffer; without one trap 2 draws nothing. */
void vdi_boot(void);

/* trap #2 (int 0x82): args[0] is d0, args[1] d1, as a program's vdi() and
 * aes() push them.  0x73 VDI call (args[1] -> parameter block), -2 GDOS
 * query (answered -2 without a GDOS), anything else -32 until the AES exists. */
LONG trap2_dispatch(const LONG *args);
LONG trap2_call(LONG d0, LONG d1);      /* the same without the AES */
LONG trap2_setvec(LONG vec);            /* Setexc(34): -1 only reads */

#endif
