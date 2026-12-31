# Changes

The newest version is on top. The full notes, with the disk images, are at the
[releases](https://github.com/slaapliedje/gem4x86/releases). Which games run is in the
[compatibility list](https://slaapliedje.github.io/gem4x86-compatibility/).

## 0.4.2 (2026-12-31)

**Fixed**

- **Windows games that crashed at random.** Two threads of a program could get in each other's way at the moment one handed over to
  the other. It was rare, but any Windows program with several threads could be hit, in every version since 0.2.
- Mouse clicks that went to the wrong place, or nowhere, in Windows games that fill the screen but whose window doesn't.
- Two mouse pointers in Windows games that draw their own.

**New**

- **Total Annihilation** (from GOG) plays, with its music.
- **CD music of Windows games from GOG,** which comes as MP3 files in place of the CD.
- The first faults of a Windows program are written to the log, which helps with reports.

## 0.4.1 (2026-12-31)

**New**

- Ultima II, V, VII (both parts) and VIII run
- Quake with 3dfx graphics (GLQuake); the first steps of Ultima IX
- MPEG-1 films in Windows programs
- USB game pads for the Xbox One and later; the control panel chooses between several pads and calibrates each
- USB keyboards, mice, pads and hubs can be plugged in and unplugged while the PC runs
- The games launcher remarks which games have been played on gem4x86, and downloads faster

**Fixed**

- The speed limit slowed down DOS games that draw a lot far too much
- Sound effects, the mouse, MIDI and memory in a number of DOS games

## 0.4 (2026-12-31)

**New**

- A launcher for the games you own at GOG
- The right speed for DOS games, with Ctrl-F11 and Ctrl-F12 to change it
- Joysticks on the game port, SideWinders among them, and USB joysticks, with a module in the control panel
- DOS games over the network (IPX), at home or over the internet with an invitation
- Five more looks for the desktop

**Fixed**

- A crash when a program was started from a disk that couldn't be read; a PC without a hard disk didn't start
- A new address when the cable moves to another network
- Old data at the end of files that got shorter
- Ctrl+Alt+Del in DOS games, CD images, slow expanded memory, icons in dialogs

## 0.3.1 (2026-12-29)

**Fixed**

- Installers with the old kind of folder window install to the folder that was chosen
- Windows programs with very large windows no longer use up the memory: Myth II runs
- 800 x 600 with 3dfx graphics has the standard timing

## 0.3 (2026-12-29)

- Atari ST games, with a joystick on the arrow keys
- The first of DirectX: DirectDraw, DirectSound and DirectInput. Myth: The Fallen Lords runs
- InstallShield 5 and Installer VISE
- Ctrl+Alt+Del ends a game that has the whole screen

## 0.2 (2026-12-28)

- The first Windows 9x programs, Unreal Tournament with 3dfx graphics among them
- Long file names on FAT disks and CDs
- A new file selector

## 0.1 (2026-12-28)

- The first release: GEM straight on the PC, with its own programs, and many for the Atari ST and for DOS
