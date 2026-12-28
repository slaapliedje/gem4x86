/* XBIOS X_SENSORS (struct sensors *): how the computer is doing. 1, or 0 without the call's structure. -1 in a field: not known here. */
#ifndef TOS_SENSORS_H
#define TOS_SENSORS_H
#define X_SENSORS 0x560B
struct sensors {
	LONG size;                      /* of this, filled in by the caller */
	LONG load;                      /* of the processor since the call before, 0 to 1000 */
	LONG cpu, graphics;             /* tenths of a degree Celsius */
	LONG fan[2];                    /* turns a minute */
	LONG battery;                   /* percent; -1: there is none */
	LONG current, voltage;          /* mA (negative: it is being used), mV */
	LONG left;                      /* mAh in the battery */
	LONG mains;                     /* 1: on the charger */
};
#endif
