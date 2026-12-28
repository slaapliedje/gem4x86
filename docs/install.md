# gem4x86 on a real PC

**The image replaces everything on the disk it is written to.** Use an empty CF card, USB stick or disk of 64 MB or more.

## What the PC needs

- A 386 or later, and a BIOS. On newer PCs switch on "Legacy" or "CSM" start in the setup; without that the image does not start yet
- 16 MB of memory or more (8 are enough for the desktop in QEMU)
- A VESA graphics card, which is nearly every one since 1994

## The image

Take it from the [releases](https://github.com/slaapliedje/gem4x86/releases) and unpack it, or make it:

    make image                          # 800x600 in 65536 colours
    FB=1024x768x16 make image           # another mode

It is then `build/gem4x86.img`. Find the name of the card or stick with `lsblk`, and look twice: `dd` asks nothing. Then, with that name in the place of `sdX`:

    sudo dd if=build/gem4x86.img of=/dev/sdX bs=4M conv=fsync status=progress

Put it into the PC and start from it.

## When something goes wrong

- **No picture:** try `FB=640x480x16`.
- **A device is missing:** open an issue with the file `C:\HWINFO.TXT`, which is written at every start. It lists the PC's cards,
  drives and network address. (If you don't want it, take the word `report` out of `C:\BOOT\GRUB\GRUB.CFG`.)
- **Keyboard:** the control panel's Keyboard module has 22 layouts.
