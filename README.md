# gem4x86

GEM as the operating system of a PC. It starts straight on the hardware, with no DOS, Windows or Linux underneath, and runs
its own programs, many Atari ST and DOS programs, and the first Windows programs side by side. Its smallest PC is a 386.

![A web browser on the GEM desktop of a real AMD K6](docs/pictures/k6-manx.png)

*The Manx browser on a real AMD K6 with a Voodoo3.*

![Unreal Tournament in a window of the GEM desktop](docs/pictures/k6-unreal-tournament.png)

*Unreal Tournament on the same PC, here in a window; full screen it uses the Voodoo3.
(Unreal Tournament is a trademark of Epic Games, who have nothing to do with this project.)*

![Speedball for the Atari ST on the same PC](docs/pictures/k6-speedball.png)

*Speedball for the Atari ST on the same PC, at the ST's full speed. (Its name belongs to its owner, who has nothing
to do with this project.)*

**Video:** [two PCs, two looks, one game of Doom over the internet](https://youtu.be/k-NOuoODLBM) (a minute and a half)

It is young: expect faults, and do not try it on a disk whose contents you need.

## What it does

- **Its own kernel,** with memory protection, multitasking, FAT16 and FAT32 with long file names, CDs, and TCP/IP
- **Drivers** for IDE and SATA disks, floppies, USB keyboards, mice and sticks, VESA graphics, a few 3dfx cards, sound cards from
  the Sound Blaster to Intel HDA, and common Ethernet cards ([list](docs/hardware.md))
- **The GEM desktop** in 16 or 32 bits of colour, with several screens that can be dragged down as on an Amiga
- **A control panel** with modules for sound, network, clock, joystick and 22 keyboard layouts
- **A games launcher** for the old games you own at GOG, sorted by what your PC can run, and DOS games with a joystick,
  at the right speed, and over the network ([how](docs/games.md))
- **New in 0.4.2:** a fix for random crashes in Windows games, and Total Annihilation. All [changes](CHANGELOG.md)

| Programs | How |
|---|---|
| Written for gem4x86 | Compiled with the [SDK](https://github.com/slaapliedje/tosx86-sdk) |
| Many for the Atari ST | Their 68000 code is emulated, their system calls are answered by the PC's own code. Many games too, with a joystick on the arrow keys ([how](docs/programs.md#atari-st-games)) |
| Many for DOS | Straight on the processor, held back to the speed a game wants ([how](docs/games.md)) |
| The first ones for Windows 9x | Straight on the processor, with our own Windows functions and a little DirectX. Unreal Tournament, Quake and the first two Myths run on a Voodoo 3 ([what else that needs](docs/programs.md#windows)), and Total Annihilation without 3dfx |

What we have tried, and what does not run: [docs/programs.md](docs/programs.md), and for games the
[compatibility list](https://slaapliedje.github.io/gem4x86-compatibility/).

## Trying it

**The quick way:** the disk image from the [releases](https://github.com/slaapliedje/gem4x86/releases). In QEMU:

    qemu-system-i386 -m 64 -rtc base=localtime -drive file=gem4x86-0.4.2.img,format=raw,if=ide \
        -device intel-hda -device hda-output -netdev user,id=n -device rtl8139,netdev=n

On a real PC: [docs/install.md](docs/install.md).

**From the source:** you need clang, lld, llvm, GNU make, Python 3 with Pillow, mtools, QEMU, and the [SDK](https://github.com/slaapliedje/tosx86-sdk)
built beside this directory (or `TOSX86_SDK=/its/path`). Then:

    make
    make run

## Your hardware

What it knows, and on what it has been tried: [docs/hardware.md](docs/hardware.md). Something is missing? A driver is a small C
file, and many can be written with nothing but an emulator: [docs/drivers.md](docs/drivers.md).

## Credits

**The desktop is [XGEM](https://github.com/FrankBRetro/xgem) by Francis C "Frank" Bullen.** He wrote its AES, its VDI and its
desktop for the Atari ST, STE, TT and Falcon. Without his work gem4x86 would have no GEM. What we fix in it is offered back to him.

It also stands on [EmuTOS](https://emutos.sourceforge.io/) (the fonts, and the answer to many a question about how a call behaves),
[Musashi](https://github.com/kstenerud/Musashi) by Karl Stenerud (the 68000), [lwIP](https://savannah.nongnu.org/projects/lwip/)
(the network), [MiNTLib](https://github.com/freemint/mintlib) and [gemlib](https://github.com/freemint/gemlib) (the libraries of its
programs) and [xkeyboard-config](https://www.freedesktop.org/wiki/Software/XKeyboardConfig/) (the keyboard layouts).

Much of the code was written with Claude Code.

## Licence

GPL, version 2 or later. The parts and their own licences are in [LICENSES.md](LICENSES.md). No code of Atari's is in it.
Atari, ST and Falcon are names of their owners, who have nothing to do with this project.
