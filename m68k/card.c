/*
 * A graphics card with 256 colours, for programs that draw into its memory themselves (ST68K.INF: 256). The screen is
 * theirs, 640 by 480, a byte a pixel (X_SCRLEND 3). Of the VDI they need little more than its colours: a workstation of
 * the card's size, vs_color and vq_color, and clearing the screen. The mouse and the keys are the native VDI's.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mint/ssystem.h>
#include <mt_gem.h>
#include "../include/tos/vm86.h"
#include "run68k.h"

int card;                               /* it is on */
static u8 *at;
static int pitch;
static short set[256][3];               /* as vs_color was told, by pen */

/* The first 16 pens have the colours the VDI's names say, wherever they are; the card's registers are in the order
 * of the ST's. */
static int reg_of(int pen)
{
	static const u8 low[16] = { 0, 255, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13 };
	return pen < 16 ? low[pen] : pen == 255 ? 15 : pen;
}

static void colour(int pen, const short *rgb)
{
	unsigned long v = (unsigned long)reg_of(pen) << 24;
	for (int i = 0; i < 3; i++) {
		int c = rgb[i] < 0 ? 0 : rgb[i] > 1000 ? 1000 : rgb[i];
		set[pen][i] = (short)c;
		v |= (unsigned long)(c * 255 / 1000) << (16 - 8 * i);
	}
	(void)__x86_trap14((long)X_SCRLEND, 8L, (long)v);
}

int card_enter(void)
{
	static const short names[16][3] = {     /* white, black, red, green, blue, cyan, yellow, magenta; and darker */
		{ 1000, 1000, 1000 }, { 0, 0, 0 }, { 1000, 0, 0 }, { 0, 1000, 0 }, { 0, 0, 1000 }, { 0, 1000, 1000 }, { 1000, 1000, 0 },
		{ 1000, 0, 1000 }, { 733, 733, 733 }, { 533, 533, 533 }, { 667, 0, 0 }, { 0, 667, 0 }, { 0, 0, 667 }, { 0, 667, 667 },
		{ 667, 667, 0 }, { 667, 0, 667 } };
	long scr[5];
	if (!__x86_trap14((long)X_SCRLEND, 3L, 0L) || !__x86_trap14((long)X_VMSCREEN, (long)scr))
		return 0;
	at = (u8 *)scr[0];
	pitch = (int)scr[3];
	card = 1;
	for (int i = 0; i < 256; i++) {
		short grey = (short)((i - 16) * 1000 / 239), rgb[3] = { grey, grey, grey };
		colour(i, i < 16 ? names[i] : rgb);
	}
	memset(at, 0, (size_t)(pitch * 480));
	return 1;
}

/* 1: the call is done; else it is the native VDI's, and `after' may have something to say about its answer. */
int card_vdi(short *c, const short *in, short *out)
{
	int pen = in[0] & 255;
	switch (c[0]) {
	case 3:                                 /* v_clrwk */
		memset(at, 0, (size_t)(pitch * 480));
		return 1;
	case 14:                                /* vs_color */
		if (in[0] >= 0 && in[0] < 256)
			colour(pen, in + 1);
		return 1;
	case 26:                                /* vq_color */
		out[0] = in[0];
		memcpy(out + 1, set[pen], 6);
		c[4] = 4;
		return 1;
	case 5: case 6: case 7: case 8: case 9: case 10: case 11: case 103: case 109: case 114: case 121: case 122: case 123:
		return 1;                       /* it would be drawn on XGEM's screen */
	}
	return 0;
}

void card_after(const short *c, const short *in, short *out)
{
	if (c[0] == 1 || c[0] == 100 || (c[0] == 102 && !in[0])) {
		out[0] = 639;
		out[1] = 479;
		out[13] = 256;
		out[35] = 1;                    /* colours, */
		out[39] = 0;                    /* of more than 32767 */
	} else if (c[0] == 102) {
		out[4] = 8;                     /* planes */
		out[5] = 1;                     /* they go through a table */
	}
}
