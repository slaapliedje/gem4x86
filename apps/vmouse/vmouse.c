/* VMOUSE.PRG: the VDI mouse under a test harness. Opens the screen
 * workstation, paints a black box in the middle, shows the cursor over it and
 * reports every change of vq_mouse_status as "VMOUSE x y buttons", while a
 * vex_butv routine counts button changes. Ends when the right button is
 * released: "VMOUSE clicks N", "VMOUSE done". First "VESC rows cols row col
 * tablet": v_escape 1, 11 then 15, and 16. tests/run.sh moves and clicks
 * through the QEMU monitor and looks at the cursor in screendumps. */
#include "tos.h"

static short vcontrl[12], vintin[128], vptsin[16], vintout[64], vptsout[16];
static short *vdipb[5] = { vcontrl, vintin, vptsin, vintout, vptsout };
static short dh;

static void vdx(short op, short sub, short npts, short nint)
{
	vcontrl[0] = op; vcontrl[1] = npts; vcontrl[3] = nint; vcontrl[5] = sub; vcontrl[6] = dh;
	trap2(0x73, vdipb);
}
static void di(short op, short a) { vintin[0] = a; vdx(op, 0, 0, 1); }

static volatile int clicks;
static void count_button(short b) { (void)b; clicks++; }

int main(void)
{
	short i;
	for (i = 0; i < 10; i++) vintin[i] = 1;
	vintin[10] = 2;
	dh = 0;
	vdx(1, 0, 0, 11);                       /* v_opnwk */
	dh = vcontrl[6];
	if (dh <= 0)
		return 1;
	short w = (short)(vintout[0] + 1), h = (short)(vintout[1] + 1);
	short e[5];                             /* v_escape: cells, cursor there and back, tablet */
	vdx(5, 1, 0, 0); e[0] = vintout[0]; e[1] = vintout[1];
	vintin[0] = 5; vintin[1] = 12; vdx(5, 11, 0, 2);
	vdx(5, 15, 0, 0); e[2] = vintout[0]; e[3] = vintout[1];
	vdx(5, 16, 0, 0); e[4] = vintout[0];
	Cconws("\033E");                        /* home the console before the cursor shows */
	di(32, 1); di(23, 1); di(25, 1);        /* replace, solid, black */
	vptsin[0] = (short)(w / 2 - 60); vptsin[1] = (short)(h / 2 - 50);
	vptsin[2] = (short)(w / 2 + 100); vptsin[3] = (short)(h / 2 + 80);
	vdx(114, 0, 2, 0);                      /* vr_recfl */

	*(void (**)(short))(void *)&vcontrl[7] = count_button;
	vdx(125, 0, 0, 0);                      /* vex_butv */
	void (*old_but)(short) = *(void (**)(short))(void *)&vcontrl[9];

	di(122, 0);                             /* v_show_c, reset */
	vdx(124, 0, 0, 0);                      /* vq_mouse_status */
	short x = vptsout[0], y = vptsout[1], b = vintout[0], seen = 0;
	printf("VMOUSE ready %d %d %d\n", x, y, b);
	printf("VESC %d %d %d %d %d\n", e[0], e[1], e[2], e[3], e[4]);
	for (;;) {
		vdx(124, 0, 0, 0);
		if (vptsout[0] == x && vptsout[1] == y && vintout[0] == b)
			continue;
		x = vptsout[0]; y = vptsout[1]; b = vintout[0];
		printf("VMOUSE %d %d %d\n", x, y, b);
		if (b & 2)
			seen = 1;
		else if (seen && !b)
			break;
	}
	vdx(123, 0, 0, 0);                      /* v_hide_c */
	*(void (**)(short))(void *)&vcontrl[7] = old_but;
	vdx(125, 0, 0, 0);
	printf("VMOUSE clicks %d\n", clicks);
	printf("VMOUSE done\n");
	return 0;
}
