/*
 * XGEM - Copyright (C) 2026 Francis C Bullen
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.  It is distributed WITHOUT ANY WARRANTY; see
 * the file COPYING for details.
 */
/*
 * setflags.c - host tool: set the GEMDOS program-header flags of a .PRG.
 *
 *   setflags FILE global     memory protection mode "global" (0x10)
 *   setflags FILE private    back to private (0x00)
 *
 * XGEM.PRG must be "global": AES code and data are executed and read by
 * every client process (the AES runs in the caller's context).  The load
 * flags for TT-RAM stay clear so XGEM loads into ST RAM, where the BLiTTER
 * can reach its text scratch buffer.
 */
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    FILE *f;
    unsigned char h[28];
    unsigned long fl;
    if (argc != 3) { fprintf(stderr, "usage: setflags FILE global|private\n"); return 2; }
    f = fopen(argv[1], "r+b");
    if (!f || fread(h, 1, 28, f) != 28) { perror(argv[1]); return 1; }
    if (h[0] != 0x60 || h[1] != 0x1A) { fprintf(stderr, "%s: not a GEMDOS program\n", argv[1]); return 1; }
    fl = ((unsigned long)h[22] << 24) | ((unsigned long)h[23] << 16) | ((unsigned long)h[24] << 8) | h[25];
    fl &= ~0xF6UL;                         /* protection mode, TT-RAM load/malloc */
    if (!strcmp(argv[2], "global")) fl |= 0x10;
    h[22] = (unsigned char)(fl >> 24); h[23] = (unsigned char)(fl >> 16);
    h[24] = (unsigned char)(fl >> 8);  h[25] = (unsigned char)fl;
    fseek(f, 22, SEEK_SET);
    fwrite(h + 22, 1, 4, f);
    fclose(f);
    printf("%s: prgflags = $%08lX\n", argv[1], fl);
    return 0;
}
