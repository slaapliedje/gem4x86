/* Sound cards: each probe starts its card on a ring and returns it, or NULL. */
#ifndef PC_SND_H
#define PC_SND_H

#include <tos/types.h>
#include <tos/sound.h>
#include "../pci.h"

#define RING 8192u                      /* frames: 32 KB of 16-bit stereo */

extern WORD *snd_ring;                  /* 32 KB below 640 KB, in one 64 KB page */
void snd_put16(ULONG at, const WORD *lr, ULONG n);

void *dma_alloc(ULONG bytes);           /* arch/pc/pc.c */
void snd_wait(ULONG ticks);             /* 5 ms each */
void snd_udelay(int us);

const struct sndcard *hda_probe(const struct pcidev *d);
const struct sndcard *ac97_probe(const struct pcidev *d);
const struct sndcard *es137x_probe(const struct pcidev *d);
const struct sndcard *cs423x_probe(void);
const struct sndcard *sb_probe(void);
void gus_pnp(void (*w)(int reg, int v));        /* gus.c: an UltraSound for DOS programs */
bool gus_init(void);
void mpu_init(void);                            /* mpu.c: a MIDI port for them */
bool fm_init(void);                             /* fm.c: a card's FM chip for them */
/* ISA DMA from snd_ring, round and round: channels 0-3 bytes, 5-7 words */
void snd_dma_start(int chan, ULONG bytes);
ULONG snd_dma_left(int chan);          /* bytes or words, less one */

#endif
