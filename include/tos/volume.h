/* XBIOS X_VOLUME: how loud things are, 0 to 100, for a control panel (kernel/sound.c) */
#ifndef TOS_VOLUME_H
#define TOS_VOLUME_H
#define X_VOLUME 0x560F                 /* (op, which, value) */
/* op 0: which one's volume
 *    1: set it
 *    2: this process mixes the last three itself into what it plays (dos/sound.c) */
enum { VOL_MASTER, VOL_SYSTEM,          /* everything; the ST's sound chip: bell, key click, Dosound */
       VOL_EFFECTS,                     /* samples: a program's own, a Sound Blaster's */
       VOL_MUSIC,                       /* a music chip, an UltraSound, MIDI */
       VOL_CD, NVOL };
#endif
