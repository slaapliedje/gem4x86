# What has been tried

gem4x86 runs programs of four kinds side by side. This is what we have started ourselves, not a list of what works in general:
most programs have never been tried, and many will not run. Some of these ran with an earlier version. Reports are welcome, of
both kinds: [open an issue](https://github.com/slaapliedje/gem4x86/issues) with the program's name, its version and what happened.

None of these programs comes with gem4x86.

## Windows

Very young: more than 500 functions of Windows 98, and as much of DirectX (DirectDraw, DirectSound, DirectInput, and
DirectShow for MPEG-1 films) as the games below need. No Direct3D: 3D graphics are 3dfx's, or drawn by the game itself. OpenGL only
where a game brings its own driver for 3dfx cards, as GLQuake does. No networking for games.

| Program | On | |
|---|---|---|
| Unreal Tournament, version 400 | AMD K6-III+ with a Voodoo 3 | Installs from its original CD, with the disc's own copy protection left as it is, and plays: 3dfx graphics, sound, mouse and keyboard. About 20 pictures a second in the intro, 25 to 30 in a match |
| Unreal Tournament, version 436 | the same | Epic's patch installs over it, and plays, without the CD |
| Myth: The Fallen Lords | the same | Installs from its original CD and plays its tutorial, with 3dfx graphics and sound, 27 pictures a second. Nothing beyond the tutorial has been tried |
| Myth II: Soulblighter, version 1.3 | the same | Installs from its original CD ("Large"), with 3dfx graphics at 640 x 480, 800 x 600 and 1024 x 768, and sound. It starts with software graphics: choose the Voodoo 3 in its Preferences. Only looked around in, not played through. In an emulator it starts with 128 MB |
| Quake (GLQuake, from GOG) | AMD K6-III+ with a Voodoo 3 | Plays, with 3dfx graphics and sound: 56 pictures a second at 640 x 480 in its own test (`timedemo demo1`). No multiplayer |
| Ultima IX (from GOG) | the same | Its opening film plays, and the Avatar walks around his house, but with only 8 to 9 pictures a second. Nothing beyond that has been tried. It needs about 256 MB |
| Total Annihilation (from GOG) | the same, without needing the Voodoo's 3D | Plays a skirmish at 640 x 480, with sound and music. The campaign, saving and other resolutions have not been tried. No multiplayer |

Not tried or not there: multiplayer, other Windows games. Ctrl+Alt+Del ends a game that has the whole screen.

For 3dfx graphics two things are needed that are not in the image:

- **3dfx's library for the Voodoo 3,** `GLIDE2X.DLL`, from [voodoo3-gem4x86](https://github.com/slaapliedje/voodoo3-gem4x86/releases): it goes into
  `C:\WINDOWS\SYSTEM`. It has a licence of its own. GLQuake needs version 0.4.1 of it.
- **Microsoft's C library** (`MSVCRT.DLL`), which Windows had and many programs bring along. gem4x86 keeps it for the others when the
  first one does.

A game like this needs a lot of memory. We have only tried it with 384 MB.

## DOS

How to set their speed, the joystick and the network: [games.md](games.md). More than 100 games from GOG have been started, most of
them for a minute by a script: see the [compatibility list](https://slaapliedje.github.io/gem4x86-compatibility/). Besides those:

Doom (with sound, also on a Gravis UltraSound), Commander Keen, Ultima I to VIII (VII and VIII as far as into the game, none to its end), Wing Commander, Tomb Raider with 3dfx graphics (with
`GLIDE2X.OVL` from the same place), RetroWP, GACS and OpenUA.

## Atari ST: applications

NEOchrome, Spectrum 512, Calamus 1.04, PageStream 2.2 and AtariWorks.

## Atari ST: games

Programs get the memory of a real ST, a 68000, and its keyboard chip.

**The joystick is on the arrow keys, Ctrl fires, Ctrl+Alt+Del ends the game.** If the screen stays black, try the space bar: some games
wait for it without a word.

A game for the ST's own screen needs to be told so, in a text file `ST68K.INF` beside it: a line `GAME.PRG low` (or `medium`, `high`),
or `* low` for everything in the folder.

Of commercial games we tried about 40, in versions whose disks hold ordinary program files:

| | |
|---|---|
| Played for a while on the K6 | Speedball, at the ST's 50 pictures a second |
| Start on the K6, at 50 pictures a second | Elite, Buggy Boy |
| React to the controls, in the emulator only | Joust, Crystal Castles, Moon Patrol, Mudpies |
| Get as far as their game or title, in the emulator only | Populous, The Sentry, Captain Blood, Gauntlet, Chase, Star Raiders, Space Quest, Deja Vu, Arkanoid, Barbarian and others |
| Do not run | Zak McKracken, Nebulus, Sundog, Xevious, Bubble Bobble, Sim City, Pacmania (beyond its title) and others |

And the 20 from the public domain that we had picked for 0.2, in the emulator only. Then one was playable; now:

| | |
|---|---|
| React to their controls | Abalone, Ballerburg, Boulder Dash (v1.2), Vector |
| Draw their game or their first screens, not played | 3D Asteroids, Air Warrior, Alien Blast, Astro Tunnel, Ataxx, Blackjack (W. Melville), Horror, Inversi |
| Counts points, but its board stays black | 2048 |
| Do not run | 1944, 3D Maze, 4k Pacman, Asteroids, BoinkOut, Bolo, Maziacs |

OpenUA's version for the ST runs too, on the real PC.

**What does not work:** disks that start from their boot sector, games that drive the floppy themselves, and tricks that need the
exact timing of the ST's screen (many intros: their picture is garbled, the game behind them may still run).
