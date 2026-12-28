/* MC146818 CMOS clock for XBIOS Gettime/Settime. The XBIOS value is DOS
 * format: date (year-1980 << 9 | month << 5 | day) << 16 | time (hour << 11 |
 * minute << 5 | second / 2), as the IKBD clock gives it on the Atari. */
#include <tos/arch.h>
#include "io.h"

static UBYTE cmos(UBYTE r)
{
	outb(0x70, r);
	return inb(0x71);
}

static void cmos_w(UBYTE r, UBYTE v)
{
	outb(0x70, r);
	outb(0x71, v);
}

static int from_bcd(UBYTE v, bool bcd) { return bcd ? (v >> 4) * 10 + (v & 15) : v; }
static UBYTE to_bcd(int v, bool bcd) { return (UBYTE)(bcd ? (v / 10) << 4 | v % 10 : v); }

ULONG arch_gettime(void)
{
	UBYTE s, m, h, d, mo, y, s2;
	do {                                /* read until two passes agree, outside updates */
		while (cmos(0x0A) & 0x80)
			;
		s = cmos(0); m = cmos(2); h = cmos(4); d = cmos(7); mo = cmos(8); y = cmos(9);
		while (cmos(0x0A) & 0x80)
			;
		s2 = cmos(0);
	} while (s != s2);
	UBYTE b = cmos(0x0B);
	bool bcd = !(b & 4);
	bool pm = !(b & 2) && (h & 0x80);
	int hour = from_bcd(h & 0x7F, bcd);
	if (!(b & 2))                       /* 12-hour clock */
		hour = (hour % 12) + (pm ? 12 : 0);
	int year = from_bcd(y, bcd) + 2000;
	if (year >= 2080)                   /* no century register we trust: 1980-2079 window */
		year -= 100;
	ULONG date = (ULONG)(year - 1980) << 9 | (ULONG)from_bcd(mo, bcd) << 5 | (ULONG)from_bcd(d, bcd);
	ULONG time = (ULONG)hour << 11 | (ULONG)from_bcd(m, bcd) << 5 | (ULONG)(from_bcd(s, bcd) / 2);
	return date << 16 | time;
}

void arch_settime(ULONG t)
{
	UBYTE b = cmos(0x0B);
	bool bcd = !(b & 4);
	int year = (int)((t >> 25) & 0x7F) + 1980;
	int hour = (int)((t >> 11) & 0x1F);
	cmos_w(0x0B, b | 0x80);             /* hold updates */
	cmos_w(0, to_bcd((int)(t & 0x1F) * 2, bcd));
	cmos_w(2, to_bcd((int)((t >> 5) & 0x3F), bcd));
	if (b & 2)
		cmos_w(4, to_bcd(hour, bcd));
	else
		cmos_w(4, (UBYTE)(to_bcd(hour % 12 ? hour % 12 : 12, bcd) | (hour >= 12 ? 0x80 : 0)));
	cmos_w(7, to_bcd((int)((t >> 16) & 0x1F), bcd));
	cmos_w(8, to_bcd((int)((t >> 21) & 0x0F), bcd));
	cmos_w(9, to_bcd(year % 100, bcd));
	cmos_w(0x0B, b & (UBYTE)~0x80);
}
