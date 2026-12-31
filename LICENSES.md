# Licences

gem4x86 as a whole is free software under the **GNU General Public License, version 2 or later** (`COPYING`). It comes
without any warranty. It contains no code of Atari's, Microsoft's or 3dfx's.

| Part | From | Licence |
|---|---|---|
| Everything not named below | gem4x86 | GPL 2 or later |
| `third_party/xgem`: AES, VDI, desktop | [XGEM](https://github.com/FrankBRetro/xgem), Copyright (C) 2026 Francis C Bullen; changed for the PC | GPL 2 or later |
| `third_party/gem4xe`: the control panel | [gem4xe](https://github.com/slaapliedje/gem4xe), partly from EmuTOS | GPL 2 or later; `src/app/cpx.h` LGPL 2.1 or later |
| `kernel/font8x16.c`, `m68k/fonts.c`: the system fonts, with € and ¤ added | [EmuTOS](https://emutos.sourceforge.io/), Copyright (C) 2001-2021 The EmuTOS development team | GPL 2 or later |
| `third_party/musashi`: the 68000 processor; changed | [Musashi](https://github.com/kstenerud/Musashi), Copyright 1998-2002 Karl Stenerud | MIT, `licenses/musashi.txt` |
| `third_party/musashi/softfloat` | gem4x86; it stands in the place of SoftFloat 2b, whose terms do not go with the GPL | GPL 2 or later |
| `third_party/musashi/softfloat/softfloat_c.c`: the same in C, for gem4pi's ARM | gem4x86 | GPL 2 or later |
| `third_party/openlibm`: the 68882's functions on gem4pi's ARM | [OpenLibm](https://openlibm.org) (FreeBSD msun, Sun's FDLIBM), by way of [ELKS](https://github.com/ghaerr/elks) | Sun's FDLIBM notice, BSD, ISC, MIT, `licenses/openlibm.txt` |
| `third_party/pl_mpeg`: MPEG-1 films in Windows programs; changed | [PL_MPEG](https://github.com/phoboslab/pl_mpeg), Dominic Szablewski | MIT, `licenses/pl_mpeg.txt` |
| `third_party/minimp3`: MP3 music in Windows programs | [minimp3](https://github.com/lieff/minimp3) | CC0 (public domain), `licenses/minimp3.txt` |
| `third_party/lwip`: TCP/IP | [lwIP](https://savannah.nongnu.org/projects/lwip/), Copyright (c) 2001-2004 Swedish Institute of Computer Science | BSD, `licenses/lwip.txt` |
| `win/fonts.c`: the letters in Windows programs, made from DejaVu Sans Condensed | [DejaVu](https://dejavu-fonts.github.io/), Copyright (c) 2003 Bitstream, Inc.; changes in the public domain | Bitstream Vera, `licenses/dejavu.txt` |
| `kernel/layouts.c`: made from the keyboard layouts | [xkeyboard-config](https://www.freedesktop.org/wiki/Software/XKeyboardConfig/) | MIT and similar, `licenses/xkeyboard-config.txt` |

Linked into the programs, from the [SDK](https://github.com/slaapliedje/tosx86-sdk):

| Library | Licence |
|---|---|
| [MiNTLib](https://github.com/slaapliedje/mintlib/tree/x86), the C library | by file: LGPL, MiNTLib licence, BSD, public domain. **gem4x86's programs use the MiNTLib.** |
| [gemlib](https://github.com/slaapliedje/gemlib/tree/x86), the GEM bindings | public domain |

The games launcher (`make games`, `apps/games`) is compiled together with the network code of
[Manx](https://github.com/slaapliedje/manx) (GPL 2 or later), which has [BearSSL](https://bearssl.org/) in it (MIT). Their sources are not in here. Beside it on the disk image is
`ROOTS.PEM`, the certificates that [Mozilla](https://wiki.mozilla.org/CA) trusts (MPL 2.0).

On the disk image (`make image`) there is also **[GRUB](https://www.gnu.org/software/grub/)**, which starts the kernel: a program of
its own, under the GPL version 3 or later. Its source, in the version used, goes with each release that has an image.
