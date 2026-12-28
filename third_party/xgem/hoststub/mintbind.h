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
/* Host-only stand-in for MiNTLib <mintbind.h>. */
#ifndef HOST_MINTBIND_H
#define HOST_MINTBIND_H
long Pgetpid(void); long Pgetppid(void); long Psemaphore(short,long,long);
long Fselect(unsigned short,long*,long*,long*); long Pkill(short,short);
long Syield(void); long Pdomain(short); long Psignal(short,long);
long Fcntl(short,long,short); long Pwaitpid(short,short,long*);
long Pnice(short); long Prenice(short,short); long Pusrval(long);
long Dopendir(const char*,short); long Dreaddir(short,long,char*);
long Dclosedir(long); long Pause(void); long Talarm(long);
#endif
