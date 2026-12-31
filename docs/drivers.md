# Writing a driver

Drivers are part of the kernel: small C files that fill in a structure of functions. There are no loadable drivers yet, and the
structures may still change, so the way in is a pull request. Once it is merged, whoever changes an interface changes your
driver with it.

A network driver is some 80 to 400 lines. `arch/pc/net/tulip.c` (170 lines) was written along this page; `rtl8139.c` is the
shortest to read.

## The interfaces

| Kind | You fill in | Declared in | Your probe goes into | Look at |
|---|---|---|---|---|
| Network card | `struct netcard`: `send`, `recv`, the address; perhaps `link`, `speed` | `arch/pc/net/net.h` | the table in `net_init`, `net.c` | `rtl8139.c` |
| Sound card | `struct sndcard`: a ring that plays for ever, `pos` and `put` | `include/tos/sound.h` | `snd_init`, `snd/snd.c` | `ac97.c` |
| Disk controller | `struct blkdev`: `read` and `write` of 512-byte sectors; then `disk_register` | `include/tos/disk.h` | `arch_disks`, `pc.c` | `ahci.c` |
| USB controller | `struct usbhc` | `arch/pc/usb/usb.h` | the table in `usb_init`, `usb.c` | `ohci.c` |
| Drawing engine of a graphics card | `fb_accel`: `fill`, `copy`, `mono` | `include/tos/fb.h` | beside `tdfx_init`, `pc.c` | `tdfx.c` |

A picture needs no driver: the card's own VESA BIOS sets the mode. An engine only makes drawing faster.

## Step by step

1. Write `arch/pc/net/mycard.c` with `struct netcard *mycard_probe(const struct pcidev *d)`. It returns `NULL`, having touched
   nothing, if `d` is not its card; else it starts the card and returns the structure.
2. Declare the probe in the header, add it to the table, and add the file to `PC_SRC` in the `Makefile`.
3. `make pc`. All warnings are errors.
4. Test it (below).

## What the kernel gives you

- `arch/pc/pci.h`: the devices found, their configuration space, `pci_bar`, `pci_enable`, and `mmu_map_io` for registers in memory
- `arch/pc/io.h`: `inb`, `outl` and the rest
- `dma_alloc(bytes)`: zeroed whole pages below 640 KB, for good, that any card can reach. Addresses are physical ones. There is
  little of it, so ask for tens of KB, not hundreds
- `net_us`, `snd_udelay` for short waits; `cmdline_has("word")` for a start word; `kprintf` for the log

## The rules

- **No interrupts of your own.** Network, sound and USB are asked 200 times a second from the timer interrupt. `send` and `recv`
  must return at once: no waiting for the card, no allocating, no `kprintf` for each frame. Between two calls 5 ms pass, so a
  network card needs buffers for some 16 frames or more.
- **Reading and writing disks** may wait, but not for ever: give up after a few seconds and return an error.
- `int`, `long` and pointers have 32 bits, in the 64-bit kernel too. The kernel uses no FPU, MMX or SSE.
- A wrong guess must do no harm. On the ISA bus, look before you write.
- **Say in the file's first lines** which chips it is for, where the facts are from, and on what it has been tried.
- **Copy no code from Linux.** Most of it is under GPL version 2 only, which doesn't fit with ours ("2 or later"). Reading there
  how a chip behaves is fine. Data sheets are best.

## Testing

In QEMU, with a card it has:

    NET=tulip tests/net.sh i386         # 19 checks: sizes, many connections, lost and late frames
    python3 tests/sound.py ac97         # records what it plays and measures the tones
    python3 tests/usb.py                # keyboards and mice on every controller
    python3 tests/hotplug.py            # the same, plugged in and unplugged 40 times
    tests/fat.sh i386 sata              # a disk controller

86Box emulates many more cards of the 1990s: write `build/gem4x86.img` to its disk and start with the word `serlog` for the log on
COM1. "Written from the data sheet, never run" is welcome too, if the file says so: somebody may have the card.

On a real PC the start word `remote=KEY` (32 hex digits) opens a link over a working network card: `tools/remote.py` reads the
log, takes screenshots, reads and writes the hardware's registers, and starts a new kernel once, so that a crash is cured by the
reset button. Only use it on a network you trust.
