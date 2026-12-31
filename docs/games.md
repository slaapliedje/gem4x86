# Playing games

Which games have been tried, and on what: the [compatibility list](https://slaapliedje.github.io/gem4x86-compatibility/).
Most have only been started for a minute, by a script. Reports of what works, and of what doesn't, are welcome there.

**Ctrl+Alt+Del ends a game** that has the whole screen, whatever it is doing.

## The launcher

`C:\GAMES\GAMES.APP` lists the games you own at [GOG](https://www.gog.com), and shows those first that suit your PC: a K6 isn't offered
a game that wants a Pentium 4. What doesn't suit it is hidden, but can be shown, with the reason.

1. The PC needs a network connection. Start the launcher; it shows a QR code.
2. Scan it with a phone that is in the same network, sign in at GOG there, and follow the page. Your password never comes near the PC.
3. Double-click a game: it is fetched. Double-click it again: it starts.

| Key | |
|---|---|
| letters | search; Esc shows all again |
| Ctrl-A | also the games that don't suit this PC |
| Ctrl-D | only those that are here |
| Ctrl-O | by year or by name |
| Ctrl-F | the folder for the games |
| Ctrl-Q | quit; the switches stay as they are for the next time |
| Tab | fetch the list again, or sign out |

The key to your library is in `GOG.KEY` beside the launcher. Whoever has that file can fetch your games: don't pass it on.
gem4x86 has nothing to do with GOG, and GOG doesn't support this. It uses the way in that other open source programs use as well.

Where a game is there for DOS and for Windows with 3dfx graphics, as Quake is, the launcher asks which one to start. A remark such as
"works great" beside a game means that somebody has played it on gem4x86.

You don't need the launcher. A DOS game in a folder starts from the desktop, by its program or its batch file.

## DOS games: the speed

Many old games run too fast on a PC that is newer than they are. For games from GOG the speed is taken from the settings they come with.
In any DOS game:

- **Ctrl-F11** slower
- **Ctrl-F12** faster

The next start uses the same speed again.

## DOS games: the joystick

Joysticks on the **game port** work: ordinary ones, and Microsoft's digital SideWinders. The control panel's **Joystick** module shows
what the stick does, and calibrates it. **USB** joysticks and game pads work too: ordinary ones (HID), and wired
pads for the Xbox 360, the Xbox One and later. On a real PC one has been tried so far, a Turtle Beach Stealth Pivot. You can plug them in and
unplug them while the PC runs; some pads want their guide button pressed before they do anything. If there is a joystick on the game port, games get that one.

DOS games know four buttons at most, and no hat. So on a digital stick the rest types keys:

| | |
|---|---|
| Hat | the arrow keys |
| Buttons 5 to 9 | Space, Enter, Tab, Esc, P |

To choose another key, in the game: hold the button or the hat, press **Ctrl-F10**, let go of both, and press the key. Ctrl-F10 a
second time instead means no key. Buttons 3 and 4 can have a key too; the game still sees them as buttons.

A beep says that it waits for the key, a higher one that it has it. In flight games the hat is best for looking around. For Wing
Commander I and II the launcher sets that up by itself, for every kind of stick.

These keys and the speed are in `GEM4X86.CFG`, a text file beside the program that was started. Delete it, and all is as before.

## DOS games over the network

Games that play over IPX, such as Doom, can do so with other PCs that have gem4x86, and with DOSBox at home. The launcher asks when it
starts such a game:

- **Host, Home** and **Join** with an empty line: the PCs in one home find each other.
- **Host, Internet** makes an invitation of 24 letters. The others type it in after **Join**. What is sent is encrypted, and nobody
  gets in without the invitation. The host's router has to open a port; most do that when asked, else the launcher says so.

*Tried: a real PC as the host, and a second one that came in from the internet. Between two real homes it hasn't been tried yet.*

## Atari ST and Windows games

How they start, and which have been tried: [programs.md](programs.md).
