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
 * LAUNCH.PRG - "Start Program..." for workspaces without a desktop.
 *
 * Started by XGEM on the workspace where the menu item was picked: shows
 * the file selector there, starts the chosen program on the same
 * workspace and quits.  Kept tiny: no stdio and a 4K stack.
 */
#include <osbind.h>
#include "gembind.h"

#include "../crt/crt.h"
CRT_STACK(4096)

static int has_ext(const char *n, const char *list)
{
    const char *d = 0, *p;
    char e[4];
    int i;
    for (p = n; *p; p++) if (*p == '.') d = p;
    if (!d) return 0;
    for (i = 0; i < 3 && d[1 + i]; i++) e[i] = (char)((d[1 + i] >= 'a' && d[1 + i] <= 'z') ? d[1 + i] - 32 : d[1 + i]);
    if (i != 3) return 0;
    e[3] = 0;
    for (p = list; *p; p += 4)
        if (p[0] == e[0] && p[1] == e[1] && p[2] == e[2]) return 1;
    return 0;
}

static char *scpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++) != 0) ; return r; }
static char *scat(char *d, const char *s) { char *r = d; while (*d) d++; scpy(d, s); return r; }

int main(void)
{
    static char path[160] = "C:\\*.*", file[16] = "", full[180], dir[160];
    WORD button, i, last = -1, gem;
    char tail[2];

    if (appl_init() < 0) return 1;
    menu_register(-1, "  Start Program");
    {
        long drv = Dgetdrv();                      /* start where XGEM lives */
        path[0] = (char)('A' + drv);
    }
    if (fsel_exinput(path, file, &button, "Start program") && button && file[0]) {
        scpy(full, path);
        for (i = 0; full[i]; i++) if (full[i] == '\\') last = i;
        if (last >= 0) full[last + 1] = 0;
        scpy(dir, full);
        scat(full, file);
        gem = has_ext(file, "PRG APP GTP ACC ");
        if (gem || has_ext(file, "TOS TTP ")) {
            if (dir[1] == ':') Dsetdrv((short)((dir[0] & ~32) - 'A'));
            if (last > 2) dir[last] = 0;
            Dsetpath(dir[1] == ':' ? dir + 2 : dir);
            tail[0] = 0; tail[1] = 0;
            if (!shel_write(has_ext(file, "ACC ") ? 3 : 1, gem, 0, full, tail))
                form_alert(1, "[1][The program could not|be started.][ OK ]");
        } else {
            form_alert(1, "[1][That file is not a program.][ OK ]");
        }
    }
    appl_exit();
    return 0;
}
