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
#ifndef STE_H
#define STE_H

#define STE_SND_ALERT 0
#define STE_SND_CLICK 1

extern WORD g_ste_sound_on;
void ste_init(int cpu16);
void ste_sound(WORD which);

#endif
