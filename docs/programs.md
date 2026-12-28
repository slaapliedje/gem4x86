# What has been tried

gem4x86 runs programs of four kinds side by side. This is what we have started ourselves, not a list of what works in general:
most programs have never been tried, and many will not run. Some of these ran with an earlier version. Reports are welcome, of
both kinds: [open an issue](https://github.com/slaapliedje/gem4x86/issues) with the program's name, its version and what happened.

None of these programs comes with gem4x86.

## Windows

New in 0.2, and very young: about 500 functions of Windows 98, no DirectX, no networking for games.

| Program | On | |
|---|---|---|
| Unreal Tournament, version 400 | AMD K6-III+ with a Voodoo 3 | Installs from its original CD, with the disc's own copy protection left as it is, and plays: 3dfx graphics, sound, mouse and keyboard. About 20 pictures a second in the intro, 25 to 30 in a match |
| Unreal Tournament, version 436 | the same | Epic's patch installs over it, and plays, without the CD |

Not tried or not there: multiplayer, other Windows games.

Two things are needed that are not in the image:

- **3dfx's library for the Voodoo 3,** `GLIDE2X.DLL`, from [voodoo3-gem4x86](https://github.com/slaapliedje/voodoo3-gem4x86/releases): it goes into
  `C:\WINDOWS\SYSTEM`. It has a licence of its own.
- **Microsoft's C library** (`MSVCRT.DLL`), which Windows had and many programs bring along. gem4x86 keeps it for the others when the
  first one does.

A game like this needs a lot of memory. We have only tried it with 384 MB.

## DOS

Doom (with sound, also on a Gravis UltraSound), Commander Keen, several Ultimas, Wing Commander, Tomb Raider with 3dfx graphics (with
`GLIDE2X.OVL` from the same place), RetroWP, GACS and OpenUA.

## Atari ST: applications

NEOchrome, Spectrum 512, Calamus 1.04, PageStream 2.2 and AtariWorks.

## Atari ST: games

Our weakest side so far. Of 20 games from the public domain that we picked by name, in the emulator only:

| | |
|---|---|
| Playable | Ballerburg |
| Start and draw their game, not played through | Abalone, Ataxx, Blackjack (W. Melville), Vector |
| Shows its title, takes no keys | Astro Tunnel |
| Do not run | the other 14 |

OpenUA's version for the ST runs too, on the real PC.

The most common reason we know: the 68000 ignores the top byte of an address, and programs made with GFA BASIC, among others, keep
something in it. gem4x86 does not allow for that yet. Games that start from their own boot sector, or drive the floppy themselves,
will not run at all.

A game for the ST's own screen needs to be told so, in a text file `ST68K.INF` beside it: a line `GAME.PRG low` (or `medium`, `high`),
or `* low` for everything in the folder.
