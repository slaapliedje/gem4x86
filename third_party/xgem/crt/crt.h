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
/* crt.h - per-program stack for the XGEM start-up code */
#ifndef CRT_H
#define CRT_H
#define CRT_STACK(n) char _crt_stack[n]; const long _crt_stksize = (n);
#endif
