/* Sound: the ST's sound chip and the Falcon's sample playback, mixed in
 * software for whatever card the back end found. */
#ifndef TOS_SOUND_H
#define TOS_SOUND_H

#include <tos/types.h>

/* A card plays a ring of stereo frames for ever; we write ahead of it. */
struct sndcard {
	const char *name;
	ULONG rate;                     /* frames a second */
	ULONG frames;                   /* the ring's length, a power of 2 */
	ULONG (*pos)(void);             /* the frame it plays now */
	void (*put)(ULONG at, const WORD *lr, ULONG n);     /* lr NULL: silence; never wraps */
	void (*music)(UWORD f);         /* how loud its own music chips are, of 32768; or NULL */
};

void snd_start(const struct sndcard *c);        /* back end: this one, it is running */
void snd_tick(void);                    /* 200 Hz, from the timer interrupt */
void snd_tick50(void);                  /* 50 Hz: Dosound */
void snd_bell(void);
void snd_click(void);
LONG vol_xbios(LONG op, LONG which, LONG v);    /* tos/volume.h */
bool snd_xbios(const LONG *a, LONG *r); /* false: not a sound call */
void snd_ended(int pid);                /* a program ended: its sounds stop */

#endif
