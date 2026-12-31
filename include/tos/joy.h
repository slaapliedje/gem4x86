/* XBIOS X_JOY (struct joy *): the joystick or pad that games get (X_JOYS chooses it), at the game port or by USB. 1, or 0
 * if there is none. */
#ifndef TOS_JOY_H
#define TOS_JOY_H
#define X_JOY 0x5618
struct joy {
	int size;                      /* of this, filled in by the caller */
	int type;                      /* 0 none, 1 an ordinary one, 2 a digital SideWinder */
	int axes;                      /* bit 0 x, 1 y, 2 twist or second x, 3 throttle or second y */
	int axis[4];                   /* -512 to 511; the middle is 0 */
	int buttons;                   /* bit 0: the trigger */
	int hat;                       /* 0 the middle, 1 up, 2 up right ... 8 up left */
	/* only for callers whose size has room for these: */
	int pad;                       /* 1: a pad, whose third and fourth axis are its second stick; 2: an Xbox's, whose buttons are
	                                * A B X Y, the shoulders, View, Menu, the sticks pressed, the guide, the triggers half way */
	int trigger[2];                /* a pad's, 0 to 1023 */
};
#define JOY_SMALL 36                    /* struct joy without those */
/* (op, struct joycal *): 0 what is set, 1 set it, for every program from now on. An axis whose three places are not in order
 * is left as it comes. While calibrating: set one of zeros, and X_JOY has the bare values. */
#define X_JOYCAL 0x561A
struct joycal { short low[4], middle[4], high[4]; };
/* X_JOYS (op, n, pointer): all of them, for a control panel. The game port's is the first, then those by USB.
 * 0: how many there are; 1: fill in the struct joyinfo of number n; 2: how it stands, a struct joy (its size filled in): as X_JOY;
 * 3: games get the one with the id *(unsigned *), or the first if that isn't there; 0: always the first. 4: that id.
 * 5, 6: read and set a struct joyset: a calibration for the one with its id. X_JOYCAL is that of the chosen one. */
#define X_JOYS 0x561B
struct joyinfo { int size; unsigned id; int type, chosen; char name[40]; };     /* size filled in by the caller; type as above */
#define JOY_PORT 1                      /* the id of the one at the game port; by USB vendor << 16 | product */
struct joyset { unsigned id; struct joycal cal; };
#endif
