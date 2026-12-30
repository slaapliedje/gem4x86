# XGEM — a re-entrant AES, VDI and desktop for MiNT on the Atari ST, STe, TT and Falcon

XGEM replaces the MultiTOS AES, the ROM VDI and the desktop with:

* **XGEM.PRG** – AES + VDI in one program, started by MiNT (`GEM=` line).
* **XDESK.APP** – the desktop, one instance per workspace.
* **XCLOCK.APP** – a desktop clock (below).
* **XGEMPREF.APP** – preferences: window dragging, grow/shrink boxes,
  draggable screens, depth gadget, 3D dialogs (below).

`make` builds three versions; install the one for your machine:

| Version | Machines | CPU | Workspace modes |
|---|---|---|---|
| `dist/STE` | ST, STe, Mega ST, Mega STe | 68000 | ST low, medium, high, 640×200 mono; STe: larger panning screens, draggable screens |
| `dist/TT` | TT030 | 68030 | ST low, medium, high, 640×200 mono, TT medium 640×480×16, TT low 320×480×256; TT high 1280×960 on a TT mono monitor |
| `dist/FALCON` | Falcon030 | 68030 | every VIDEL mode the connected monitor can show: 2, 4, 16, 256 colours and true colour, 320/640 wide, 200/240/400/480 lines (overscan from `XGEM.CNF`), and the ST compatible modes |

## What it does

**Re-entrant AES.** AES calls are trampolined back to *user mode inside the
calling process* (`traps.S`). There is no AES dispatcher that programs queue
behind: any number of programs can be inside `evnt_multi`, `form_do`,
`objc_draw` or a window drag at the same time, each preempted by MiNT like
normal code. Shared tables are protected by MiNT semaphores wrapped as
recursive mutexes; per-caller state lives in the caller's APP record. Every
program draws through its own private VDI handle, so attribute changes never
leak between processes. A small server process owns the keyboard, mouse,
window gadgets and menu bars and only routes events into per-program queues;
sleeping programs block in `Fselect()` on their own FIFO and cost no CPU.

**Re-entrant VDI.** No per-call globals: everything is in the workstation or
on the stack. The only shared resources — the BLiTTER, the text scratch
buffer, the handle table — are claimed with `TAS`; a nested entry that finds
one busy takes the software path instead of waiting, so a call is never
blocked or corrupted.

**BLiTTER everywhere, with an exact software fallback.** Every raster
operation is expressed as a BLiTTER job (halftone, HOP, 16 logic ops, end
masks, skew, FXSR, X/Y increments). `blt_hw` runs it on the chip in shared
bus mode with the restart loop; `blt_sw` is a bit-exact C emulation of the
same chip. Fills, patterns, `vro_cpyfm`, `vrt_cpyfm`, scrolling, icon and
image drawing, long spans, text (strings are composed in a 1-plane buffer
and expanded in one blit per plane), alert/menu/file-selector background
save and restore, and window moves (one blit of the whole window, then
redraws only of the uncovered strip) all use it. Switch it off in
`XGEM.CNF` (`blitter=off`) or live from XDesk → Options → BLiTTER; output is
identical either way. `make hosttest` fuzz-tests the emulation against a
pixel reference (20 000 random copies incl. overlapping/backward with all
16 ops, 5 000 pattern fills, at 1, 2, 4 and 8 planes).

**Workspaces.** Up to 8, each with its **own resolution, bit depth, palette,
framebuffer, menu bar, desktop and window stack**. GEM programs can be
launched onto any workspace; they keep running and drawing while it is
hidden, so switching is instant and needs no redraw. `wind_update` locks
only one workspace, so programs on different workspaces never wait for each
other. Physbase/Logbase/Getrez/Setcolor/Setpalette are hooked per process, so
even programs that poke the screen directly see their own workspace.
`shel_write(5, …)` (resolution change) opens a new workspace in that mode
instead of rebooting the desktop.

**TT and Falcon.** The 68030 versions add their machines' video modes
and colour hardware. Each workspace can be in any mode the monitor shows,
and switching workspaces reprograms the shifter (TT) or VIDEL (Falcon) and
loads that workspace's palette — a TT can have a 320×480 256-colour paint
workspace next to a 640×480 16-colour one; a Falcon on VGA a true-colour
320×240 workspace next to a 640×480 two-colour one for text. The VDI draws
all of them:

* **8 planes (256 colours)** with the same interleaved-plane raster engine;
  pens follow Atari's VDI (pen 1, black, is pixel 255; pen 255 is pixel 15).
  The palette is 256 entries of the TT's 4096 or the Falcon's 262 144
  colours; the default has the 16 TOS colours, a 6×6×6 colour cube and a
  grey ramp.
* **Falcon true colour (16-bit RRRRRGGGGGGBBBBB pixels)** with its own
  raster paths: pattern fills in every writing mode, spans, pixels,
  mono→colour expansion (text, icons, `vrt_cpyfm`), `vro_cpyfm` with all 16
  logic ops (still BLiTTER jobs: a true-colour bitmap is a one-plane bitmap
  sixteen times as wide, so copies and solid fills never need shifting),
  `vr_trnfm` between 16 standard planes and packed pixels, the mouse
  pointer, colour icons and wallpapers. `vs_color` sets a pen's colour;
  each pen is a 16-bit colour, as in NVDI.
* True colour has no palette, but the Falcon still draws the screen border
  from colour register 0, so switching to a true-colour workspace sets it
  to that workspace's pen 0 (and follows theme changes) instead of leaving
  the previous workspace's colour there — an Amiga theme's blue, say.
* The Falcon's VIDEL timings come from TOS itself: when a workspace is
  made, XGEM calls `VsetMode()` for its mode, reads the VIDEL registers
  back and puts the displayed workspace's registers back (the screen
  flickers for a frame); switching workspaces then writes the saved
  registers in the order TOS programs them. The Falcon's BLiTTER is used,
  with the 68030 data cache flushed after each job.
* Programs see their own workspace through the TT and Falcon XBIOS calls
  too: `EgetShift`, `EsetColor`, `EsetPalette`/`EgetPalette`, `VsetMode(-1)`,
  `VsetRGB`/`VgetRGB`. Calls that would change the mode are ignored — a
  program never changes the resolution under the others. `Getrez` gives 4,
  6 or 7 for the TT modes and the nearest ST resolution for Falcon modes.
* The workspace popup's **New Workspace…** lists the modes for the monitor
  that is connected; on an RGB monitor or TV, **Overscan Modes…** at its
  foot lists the Falcon overscan modes (384 or 768 wide, 240 or 480 lines) (a TT mono monitor shows only TT high; a Falcon on an
  SM124 only ST high), and so does XDesk's Launch dialog (`<` `>` step
  through them). In `XGEM.CNF` a mode is written `ttlow`, `ttmed`,
  `tthigh`, or on the Falcon `WIDTHxHEIGHTxCOLOURS` (`640x480x256`,
  `320x240xtc`, overscan `768x480x16`) or `falcon:0x…` with any `VsetMode`
  code. A mode the
  monitor cannot show falls back to the one the machine booted in.
* `docs/tt_falcon.png` shows the themes drawn by the real AES and VDI
  (`make themeshots`) in Falcon 640×480×256, Falcon 320×240 true colour
  and TT 320×480×256.
* The TT and Falcon versions have no draggable screens (only the STe's
  video address counter can be reloaded mid-frame) and no larger-than-screen
  panning workspaces; the DMA sound chimes work on both.

Colour monitors can also have a **640×200 two-colour workspace**
(`workspace=medmono`). The ST has no such video mode, so it is shown in
medium resolution: GEM sees one plane and two colours, and the VDI draws
only into plane 0 of medium-res memory, leaving plane 1 clear. Programs
that ask XBIOS `Getrez` are told medium resolution.

**Draggable screens (STe).** As on the Amiga, every workspace is a screen
that can be dragged up or down by the empty part of its menu bar (not a
menu title or the workspace name). Screens stay where they are left, any
number can be dragged, and they are stacked front to back: each display
line shows the frontmost screen that starts at or above it, so dragging a
screen down uncovers the ones behind it, and lines above every screen are
black. Each screen keeps its own resolution, colour depth and palette: a
low-res 16-colour screen can sit above a medium-res one, above another
low-res one. Switching workspace (keys, gadget, popup) brings that screen
to the front where it is. Clicking a bar without moving it changes nothing
(a wobble of a line or two is ignored); dropping a screen within a few
lines of the top snaps it up.

How it works: each frame the display is a list of bands, one per visible
run of a screen. A hook on the hardware VBL (ahead of TOS) sets the first
band up during the vertical blank and arms MFP Timer B; each band boundary
gets one interrupt, asked for a dozen lines early because MiNT's 200 Hz
timer and the keyboard handler share the interrupt level and can hold it
off for several lines. The interrupt polls the video counter until the band
above has fetched its last line, then in that line's border loads the next
band's palette, address (the STe video counter is writable), shifter mode
and line offset, and arms the timer for the band after. The list is built
afresh every frame, so a late interrupt costs one frame at worst. The
pointer moves across bands onto whichever screen it is over; clicks go to
that screen and keys to the screen last clicked. While the display is
split, drawing uses the software renderer instead of the BLiTTER, whose
bus hogging could delay the interrupts, and each split costs about a dozen
lines of busy waiting. This needs an STe (the plain ST cannot change the
video address mid-frame) and a colour monitor. `make SCREENDRAG=0` leaves
the feature out; `make hosttest` checks the band lists against a model of
the shifter.

**Workspace popup.** Every menu bar ends with the workspace name and an
Amiga-style depth gadget. The workspaces form a stack, in the order they
were made: the gadget on the active screen sends it to the back, which
brings up the next one, so repeated presses step round them all; on a
screen that is showing but not active it brings that screen to the front.
Once screens have been dragged and restacked, the stack (and so the
stepping order) follows the restacking. Clicking
the name opens a popup that does what XDesk's Workspace menu used to: go to
any workspace (the current one ticked), open a new workspace in any mode
the monitor can show (low, medium, medium mono, and 640×400 on an STe),
close this workspace (straight away if it is empty, otherwise when its last
program quits), close all empty workspaces, and choose the theme. The last
line shows the free memory (the largest free ST plus alternate RAM block).

**Themes.** Each workspace has a theme of its own, chosen from the popup
(**Theme: …**), with `theme=` in `XGEM.CNF` for new workspaces, or as the
fifth field of a `workspace=` line. A theme changes everything the AES
draws: window frames and gadgets, title, info and scroll bars, menus,
dialogs and alerts, the file selector, the menu bar and the desktop
background. XDesk follows with matching icons.

| Theme | Look |
|---|---|
| `tos4` (default) | TOS 4.0x: bevelled grey 3D with 16 colours, the monochrome TOS 4 look with fewer |
| `tos2` | TOS 2.0x: flat black and white in every mode, no 3D dialogs |
| `magic` | MagiC: grey 3D with 16 colours; on the active window a rule either side of the centred title; black wedge sizing gadget; dotted menu separators; green dithered desktop |
| `amiga13` | AmigaOS 1.3 Workbench, drawn from measurements of real Workbench screens: white title bars with two double-line blue rules (solid on the active window, broken on the others); separate "to back" and "to front" depth gadgets at Workbench width; square-and-dot close gadget; shaft-and-arms scroll arrows; overlapping-box sizing gadget; blue scroll channel with a white knob; menus blue on white, highlighted orange on black |
| `amiga20` | AmigaOS 2.x Workbench, measured the same way: bevelled title bars, blue when active and grey otherwise; upright close box; zoom box left of the depth gadget, which sits outermost; white highlights in the gadgets of the active window, grey in the others; chevron scroll arrows grouped in the corner with the white-wedge sizing gadget; black-outlined knob, white when active; black menu bar with grey titles, black drop-downs with white text, highlighted white with blue text; grey 3D buttons even in 4 colours |
| `win31` | Windows 3.1: navy title bars with the name centred (white with black text when inactive); the system menu box on the left, minimize and maximize arrows on the right; grey 3D buttons; a light checkered scroll channel; menus highlighted navy; grey desktop |
| `win95` | Windows 95: windows bevelled all round; navy title bar with a bold name on the left (grey when inactive); minimize, maximize and close buttons on the right; the sizing grip; grey menus highlighted navy; teal desktop |
| `cde` | CDE (Motif): every part a raised panel; the active frame dusty rose, the others slate blue; window menu bar on the left, minimize and maximize squares on the right; sunken scroll trough, grooved knob; slate menus; steel-blue backdrop |
| `wmaker` | Window Maker (NeXTSTEP): black title bar with white text (grey when inactive); miniaturize on the left, close on the right; scroll arrows together at the corner; dimpled knob; slate-purple desktop |
| `sunset` | XGEM's own: an orange-to-magenta title bar with shadowed white text, peach frames and menus, plum desktop |

The Amiga themes put the Workbench colours into pens 0–3, so GEM programs
on that workspace come out white on blue (1.3) or black on grey (2.0) like
Amiga programs; switching back to a TOS theme restores the TOS colours.
The other desktops leave every pen alone: their colours are true-colour
pens beyond the first 16, so they need 16 or 32 bits a pixel; with 16
colours they make do with TOS's, with fewer they look like TOS 2.
In AmigaOS 2.0, icons sit in raised boxes as on Workbench (pressed in when
selected) with their labels on the backdrop; XDesk leaves room for them.
Amiga gadget artwork is drawn pixel for pixel at Amiga hires size, which is
exactly ST medium resolution; low resolution halves the widths and the
640×400 mono screen doubles the heights, so the gadgets keep their shape.
The Amiga title-bar gadgets also have their Workbench widths.
Window borders keep the same size in every theme, so programs never see
their work areas move when the theme changes. Programs on the workspace are
sent message `XM_THEME` (0x5854), and `appl_getinfo(XGI_THEME)` returns the
current theme. `make themeshots` draws every theme in low, medium and
640×200 mono with the real VDI and AES code and saves them as PNGs.

Themes are a build option: `make THEMES=0` builds an XGEM that always looks
like TOS 4 and leaves the other looks out.

**Background priority.** Programs on workspaces that are not displayed run
`bgnice=` MiNT priority steps lower (default 6), so the workspace you are
using stays responsive while others keep working. Switching workspace gives
the programs there their priority back straight away; programs started on a
hidden workspace are lowered within a second. A program started by a lowered
program inherits its lower priority (MiNT copies it), and the AES accounts
for that. Only programs registered with the AES are adjusted afterwards, so
a TOS program started inside MSTerm on a hidden workspace (by a script,
say) keeps the lowered priority it inherited until it ends.

**VDI workstations.** The table holds `vdihandles=` workstations (default
256, up to 1024). `v_clsvwk` gives a handle back straight away (only the
program that opened it can close it). Each handle records which process
opened it, so a program that exits or crashes without `v_clsvwk` doesn't
leak its handles either: they are freed when the AES notices the program
has gone, and before any `v_opnvwk` is refused for lack of space.

Switch with **Ctrl+Alt+1…8** to go straight to a workspace, **Ctrl+Alt+←/→**
for the previous/next one in the stack (Ctrl+Alt+F1…F8 also works on real hardware, but
emulator hosts usually grab it), the depth gadget at the right of each menu
bar, or the workspace popup on the name next to it. The keys and the gadget
switch at once even while programs are busy drawing.

**STe / Mega STe hardware** (detected from the `_MCH` cookie, ignored on ST):
* 4096-colour palette (12-bit, with the STe's rotated LSB encoding);
* workspaces larger than the screen (e.g. 640×400 in medium), panned
  by the VBL using the STe line-offset and fine-scroll registers;
* word-aligned (not 256-byte) screen bases;
* DMA-sound chimes for alerts and a click on workspace switch, with the
  LMC1992 set up over Microwire (YM bell on a plain ST);
* Mega STe 16 MHz + cache (`cpu=16`).

**XDesk** works like the Falcon TOS 4.04 desktop:

* **Desktop icons.** Drives, the trash can and a printer. Files, folders and
  programs dragged out of a window onto the desktop become icons of their
  own. All of them can be moved, relabelled with Show Info, given another
  icon with Install Icon, or taken away with Remove Desktop Icon; Install
  Devices brings back drives that were removed and picks up every drive
  that exists, A: to Z: (`Drvmap()`, so under MiNT also `U:` and network
  or RAM drives).
* **Drag and drop.** Drop files on a folder, drive or window to copy them
  (Control moves them), on the trash to delete them, or on the printer to
  print them. Drop a document on a program to open it with that program.
  Desktop file icons drop the same way; dropped on the trash, XDesk asks
  whether to remove only the icon or delete the file too.
* **File** menu: Open, Show Info (rename, read-only; folders show their
  file, folder and byte counts; drives show free space), New Folder,
  Search… (wildcards; it walks the folder tree from the top window or the
  selected drive and shows each match in a window), Close, Close Window,
  Select All, Delete, Format… (floppy, single or double sided, with a
  volume label), Run on Workspace…, Start Program…, Quit.
* **View** menu: Show as Icons or Text, Sort by Name, Date, Size or Type,
  No Sort, Size to Fit, and Set File Mask… for each window.
* **Options** menu:
  * Install Icon… for a desktop icon, or for every file with the selected
    file's extension.
  * Install Application… gives a program a document type, a boot status
    (Auto starts it with XDesk), the parameter form (file name or full
    path) and a function key.
  * Desktop Configuration… for the function keys F1–F10.
  * Set Preferences… for confirming deletes and copies, and asking before
    overwriting.
  * Set Color & Style… for the desktop colour and pattern and the window
    background.
  * Set Video… opens a new workspace in the chosen mode; XGEM never
    changes the resolution under running programs.
  * Save Desktop and Read .INF File…, Print Screen, the BLiTTER switch, the
    workspace palette editor and wallpaper. (Free memory is shown at the foot
    of the workspace popup.)
* **Keys.** ^O ^I ^N ^F ^U ^W ^A ^Q, Delete, Esc refreshes the top window,
  Alt+letter (A–Z) opens that drive, F1–F10 start installed programs.

Save Desktop writes `C:\XGEM\XDESK.INF` (icons and their positions,
removed drives, applications, icon assignments, preferences, colours, view
settings and open windows); XDesk reads it when it starts. Labels saved by
earlier XDesk versions are still read.

**Look.** Windows are drawn in the TOS 4 style: bevelled grey gadgets,
title and info bars on 16-colour workspaces, the monochrome TOS 4 look
(dithered title bar on the active window) on 2- and 4-colour ones.
Windows grow and shrink as they open and close (`animate=on|off`). The
AES draws colour icons (`G_CICON`); XDesk's drive, floppy, folder,
document, program and trash icons come in 16-colour, 4-colour and mono
versions, half-height on 640×200 screens. Each workspace can have a
Degas wallpaper (`.PI1/.PI2/.PI3`, scaled to fit), set in `XGEM.CNF` or
from XDesk → Options → Wallpaper…. By default the picture's palette is
loaded but remapped so text stays legible: pen 0 white, pen 1 black and,
on 16 colours, pens 8/9 grey for the window frames, with the picture's
colours clustered into the rest (`wallpaper_palette=system` keeps the
workspace palette instead).

**Dialogs only stop their own program.** `form_do`, alerts, the file
selector and `form_dial` dialogs live in a frameless AES dialog window owned
by the calling program. Every other program keeps running and drawing; their
rectangle lists simply exclude the dialog, and if one of their windows is
dragged over it the AES repaints the dialog itself. While a program waits in
a dialog, the AES repaints that program's own windows from a snapshot taken
when the dialog opened (anything not visible at that moment is requested with
`WM_REDRAW` once the dialog closes). Clicking any window of the waiting
program brings its dialog forward; its menus wait too.

**TOS 4 dialogs.** On 16-colour workspaces objects with the AES 4 3D flags
(`FL3DIND`, `FL3DBAK`, `FL3DACT`) are drawn bevelled on grey, and with
`dialogs3d=all` ordinary dialogs from older programs get the same treatment.
The alerts and the new file selector (directory and selection fields, file
list with closer and mask bar, scroll bar, a button for every drive that
exists, A–Z including MiNT's `U:`, up to 24) use it; on 2- and 4-colour
workspaces they stay flat.

**Window gadgets.** An iconify gadget (`iconify=all|aware|off`) sits next to
the closer, and an Amiga OS 2 style depth gadget (`depth=on|off`) left of
the fuller.
Programs that support AES 4.1 iconify (`SMALLER`, `WM_ICONIFY`,
`WF_ICONIFY`) do it themselves; for all others the AES shrinks the window to
an icon along the bottom of the desktop, paints it, and keeps the program
unaware (it still sees its normal window geometry and gets no rectangles to
draw into). Double-click or press the gadget again to restore. The depth
gadget sends a window that nothing covers to the back and brings a covered
one to the front.

**Opaque window dragging.** With `windrag=opaque` (or XGEMPREF) a window
dragged by its title bar moves with its contents instead of as an
outline: the AES moves it itself as the mouse moves — one BLiTTER copy of
the whole window when it is on top, a redraw otherwise — and tells the
program where it ended up with one `WM_MOVED` at the end, which the
program's `wind_set` then confirms.

**Preferences (XGEMPREF.APP).** One dialog for opaque window dragging, the
grow/shrink boxes, the STe's draggable screens (greyed elsewhere), the depth
gadget and the 3D dialogs (off, flagged, all). **Use** applies them at
once through the new `XG_PREFS` call; **Save** also writes them into the
`XGEM.CNF` that XGEM read (`XG_CNFPATH`), replacing those lines or adding
them, and leaves the rest of the file as it was.

**Desktop clock (XCLOCK.APP).** An analogue clock in a window that can be
moved, resized (the face scales and stays round on screens with tall or
wide pixels) and fulled. The Options menu switches the second hand and the
date line (DD/MM/YY) on and off. It follows the workspace's theme: the
Workbench clock in the Amiga themes (white face, black hands, blue or
orange second hand on grey or blue), a white face on grey with a red
second hand in TOS 4, black on white in two colours. Only the hands that
moved are redrawn each second; the odd seconds between GEMDOS's two-second
steps come from the 200 Hz timer. Position and options are kept in
`XCLOCK.INF` beside the program. Start it from XDesk, or at boot with
`run=1,C:\XGEM\XCLOCK.APP`.

## Desktops and workspaces

By default (`desktops=first`) XDesk runs only on workspace 1. It can start
programs on any workspace: **File > Start Program...** opens the file
selector and then asks which workspace to use (an existing one, or a new
one in any mode the monitor supports); **Run on Workspace...** does the same
for a program selected in a folder window. A workspace without a desktop
shows a small built-in menu bar while no program there has a menu: **XGEM**
(*Start Program...*, *Open Desktop*); workspaces themselves are managed from
the popup on the workspace name at the right of every menu bar.
Every program's Desk menu on those workspaces gains *Start Program...* and
*Open Desktop* entries. Pressing any key closes an open menu, so the
workspace keys always work. *Open Desktop* starts an XDesk on
that workspace on demand (also on workspace 1 if you quit its desktop).
Both use `LAUNCH.PRG`, a tiny helper that shows the file selector on that
workspace, starts the choice there and quits. **Close Empty Workspaces** in
the workspace popup tidies up. Set `desktops=all` for a separate XDesk
on every workspace instead.

## Memory

XGEM is sized to run on a 4 MB ST alongside MiNT. Approximate figures
(measured for 68000 code; exact numbers depend on the compiler):

| | |
|---|---|
| XGEM.PRG code | ~110 KB (no C library is linked: own start-up code in `crt/`) |
| XGEM fixed tables | ~65 KB (24 programs, 40 windows) |
| VDI workstations | 55 KB for 256 (`vdihandles=`, 220 bytes each) |
| Shared AES heap | 64 KB (`aesheap=`, alerts, file selector, small buffers) |
| Server stack | 16 KB |
| XDesk | ~80 KB, LAUNCH.PRG ~8 KB while its selector is open |
| Each extra workspace | 32 KB of ST RAM screen (+ XDesk if you open a desktop there) |
| Each open XDesk folder window | ~7 KB + 24 bytes per file |
| Wallpaper (optional) | 32 KB of ST RAM per workspace that has one |
| Dialog backing store | only while a program waits in a dialog, freed after |

The programs are linked without MiNTLib: `crt/crt0.S` shrinks each
program's memory to exactly text + data + bss (the stack is a fixed array,
16 KB for XGEM, 12 KB for XDesk, 4 KB for LAUNCH), so none of them can hold
on to more memory than it was built with. If XGEM cannot start it prints the
reason and the largest free ST/alternate RAM blocks on the console before
returning to MiNT.

The default `XGEM.CNF` starts one workspace; create more from the workspace
popup when you need them. Themes add about 6 KB to XGEM (`make THEMES=0`
leaves them out). GDOS fonts and wallpapers are loaded into
their own memory, not the AES heap, and XDesk only allocates its file-copy
buffer while it is copying.

## Install

1. `make` with the MiNT cross toolchain (`m68k-atari-mint-gcc`, MiNTLib).
   It builds `dist/STE`, `dist/TT` and `dist/FALCON` (`make ste`, `make tt`
   or `make falcon` builds just one).
2. Pick the folder for your machine and copy its `XGEM\` to `C:\XGEM\`.
   The TT and Falcon versions check the machine (`_MCH` cookie) and stop
   with a message on any other; the ST version cannot show TT or Falcon
   modes.
3. In `MINT.CNF` set `GEM=C:\XGEM\XGEM.PRG` (see `MINT_ADD.CNF` next to it).
4. Edit `C:\XGEM\XGEM.CNF` (workspaces, shell, `tosrun`, fonts, autoruns),
   or run `XGEMPREF.APP` for the common settings. Each version's copy
   already has that machine's workspace examples. (XGEM now reads the whole
   file; earlier versions stopped after its first 2 KB, so settings near
   the end - `vdihandles`, `bgnice`, `log` - were ignored.)

### MiNT exits with code 65502 (-34) and never starts XGEM

MiNT reads `MINT.CNF` from the *boot drive*. Under Hatari with a GEMDOS
(host-folder) drive, a 4 MB machine can boot with A: as the boot drive
even though "Boot from HD" is on. MiNT then looks for
`A:\MULTITOS\MINT.CNF`, finds nothing, falls back to `A:\MULTITOS\GEM.SYS`
and quits with "path not found". A `--trace gemdos` log shows
`Dsetdrv(0x0)` followed by `Fsfirst("A:\MULTITOS\MINT.CNF")`.

Fix: copy `AUTO/BOOTC.PRG` (in each version's folder) into `C:\AUTO\` so it runs **before**
MiNT. It sets the boot drive and current drive to C: (only if a C: drive
exists) and prints `BOOTC: boot drive set to C:`. Hatari's emulated drives
list AUTO programs alphabetically, so the name already runs first. On a
real disk, AUTO programs run in the order they were copied, so copy MiNT
out, copy `BOOTC.PRG` in, then copy MiNT back. `BOOTC.PRG` is 150 bytes,
hand-assembled by `tools/bootc/mkbootc.py` (source in `bootc.S`).

`XGEM.PRG` is marked memory-protection "global" by the build (all programs
execute AES code). On a 68000 there is no memory protection anyway; on the
TT and Falcon run MiNT without memory protection.

## Status and limits — please read

* The STe version has been brought up under Hatari. **The TT and Falcon
  versions have not yet been compiled for the target or run**: every C
  file of all three versions is syntax-checked natively (`make hostcheck`),
  the raster engine is fuzz-tested at 1, 2, 4 and 8 planes and in true
  colour, the pen mapping and Falcon mode lists are checked
  (`make hosttest`), and `make themeshots` draws every theme through the
  real AES and VDI in TT and Falcon modes too — but the shifter/VIDEL and
  palette code needs a first run under Hatari (TT and Falcon) or on the
  machines.
* Outside the STe's draggable screens the display shows one workspace at a
  time; the modes on offer depend on the monitor (an ST needs a colour
  monitor for low/medium and a mono one for high).
* Not implemented: `v_contourfill`, text rotation, `v_cellarray`, colour
  icons inside RSC files (shown as plain boxes; colour icons built by programs work), `appl_tplay/trecord`,
  in-place multi-plane `vr_trnfm`, the Falcon's overlay mode, TT hyper-mono
  and smear modes, user-defined multi-plane fill patterns in true colour
  (drawn from their first plane).
* Line-A drawing by old programs only appears correctly on the front
  workspace.
* TOS programs launched without `tosrun=` write to the BIOS screen, which
  no workspace displays.

## License

XGEM (XGEM.PRG, XDesk, XClock, XGEM Preferences, LAUNCH, BOOTC and the
build and test tools) is Copyright (C) 2026 Francis C Bullen and is free
software: you can redistribute it and/or modify it under the terms of the
GNU General Public License as published by the Free Software Foundation,
either version 2 of the License or (at your option) any later version. It
comes with ABSOLUTELY NO WARRANTY. The full text is in `COPYING`, which
`make` copies next to the programs in every version's folder.

Not covered: the screenshots of the real AmigaOS Workbench that the
Amiga themes were compared against (`docs/amiga13_vs_wb13.png` and
`docs/amiga20_vs_wb21.png` in a working copy) belong to their owners and
are not part of the published repository. `tests/hostfont.h`
(host previews only, never in the Atari build) is rendered from the
DejaVu Sans Mono font, whose licence allows this.

## Source map

| File | Contents |
|---|---|
| `src/traps.S` | trap #2/#14 entry, user-mode trampolines, mouse vector, VBL |
| `src/vdi_blit.c` | BLiTTER jobs: hardware backend + exact software emulation |
| `src/vdi_rast.c` | fills, copies, expansion, spans, pixels, `vr_trnfm`; Falcon true colour |
| `src/vdi_prim.c` | lines, polygons, GDPs, markers, patterns |
| `src/vdi_text.c` | ROM + GDOS fonts, text composition and effects |
| `src/vdi_scr.c` | workspace modes (ST/TT/Falcon), framebuffers, palettes, video switching, STe panning and screen bands, cursor |
| `src/vdi_main.c` | VDI dispatcher, workstations, attributes, inquiries |
| `src/ste.c` | DMA sound (STe/TT/Falcon), Microwire, Mega STe speed |
| `src/aes_core.c` | dispatcher, locks, queues, `appl_*`, `evnt_*`, XGEM calls, XBIOS hook |
| `src/aes_wind.c` | windows, rectangle lists, frames, exposure, blitter moves |
| `src/aes_objc.c` | object drawing, find, edit |
| `src/aes_form.c` | `form_*`, alerts, `graf_*`, mouse forms |
| `src/aes_menu.c` | menu bars, drop-downs, MultiTOS desk menu, popups, the workspace popup |
| `src/aes_theme.c` | themes: pens, palettes, menu colours |
| `src/aes_rsrc.c` | `rsrc_*`, `shel_*`, launching onto workspaces, file selector |
| `src/aes_srv.c` | `main`, configuration, input routing, gadgets, workspaces |
| `desk/` | XDesk, XClock (`xclock.c`), XGEM Preferences (`xgempref.c`), LAUNCH, and their bindings (`gembind.h` documents the XGEM calls) |
| `tests/` | BLiTTER fuzz test, screen-band test, true-colour and Falcon-mode test (`make hosttest`), theme previews (`make themeshots`) |
| `include/xgem.h` | the XGEM extension API for applications |
