/* XBIOS X_JOY (struct joy *): the joystick at the PC's game port. 1, or 0 if there is none. */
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
};
/* (op, struct joycal *): 0 what is set, 1 set it, for every program from now on. An axis whose three places are not in order
 * is left as it comes. While calibrating: set one of zeros, and X_JOY has the bare values. */
#define X_JOYCAL 0x561A
struct joycal { short low[4], middle[4], high[4]; };
#endif
