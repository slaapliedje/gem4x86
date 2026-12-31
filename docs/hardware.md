# Hardware

**Real**: runs on a real PC. **Emulated**: tried in QEMU or 86Box only. **Untried**: written from documents, never run.
Reports are welcome, also of what works: open an issue with the file `C:\HWINFO.TXT`.

| | Real | Emulated | Untried |
|---|---|---|---|
| **PCs** | AMD K6-III+ on an Asus P5A-B; MacBook Pro of 2009 | 386 to Pentium II | |
| **Disks** | IDE (CompactFlash), SATA (AHCI), CD and DVD on IDE, floppies and Gotek, USB sticks (EHCI) | USB sticks on UHCI, OHCI and xHCI | |
| **Network** | 3Com 3C905C; Nvidia MCP79 | 3Com 3C509B, 3C900B, 3C905, 3C905B; Realtek 8139; Intel PRO/100 and PRO/1000; AMD PCnet; DEC Tulip 21040 and 21143; NE2000 and its kin | Realtek 8169, 8168, 8111; 3Com 3C590, 3C595, 3C980; DEC 21041, 21140, 21142 |
| **Sound** | Crystal CS4237B; Gravis UltraSound PnP (InterWave), OPL3 and MPU-401 for DOS programs | Sound Blaster 2.0, Pro and 16; AC'97; Ensoniq AudioPCI; Intel HD Audio | |
| **USB** | OHCI, EHCI; keyboards, mice, Apple's trackpads; plugging in while it runs (a game pad) | UHCI, xHCI, hubs; plugging in while it runs (keyboards, mice, hubs) | |
| **Joysticks** | Microsoft SideWinder Force Feedback Pro on the game port (no force feedback); an Xbox pad on USB (Turtle Beach Stealth Pivot) | ordinary USB ones (HID) | ordinary ones on the game port; wired Xbox 360 pads |
| **Graphics** | any with a VESA BIOS; the drawing engine of the 3dfx Voodoo 3 | | |

USB disks and USB network adapters have to be plugged in when the PC starts.

Not there: Wi-Fi, SCSI, NVMe, an image that starts by EFI (the kernel can, through GRUB: so it ran on the MacBook), printers but by the parallel port.

## Wanted

These have an emulator to write them with, so no old card is needed:

- **Network:** 3Com 3C503, WD8003/8013, PCnet on ISA, virtio-net, USB network adapters
- **Sound:** C-Media CMI8338 and 8738, VIA's AC'97, Aztech, OPTi, Pro Audio Spectrum 16
- **Disks:** NVMe; SCSI by NCR/Symbios 53C8xx, BusLogic, Adaptec 154x and 2940, AMD 53C974; SD card readers
- **Drawing engines:** S3 Trio and ViRGE, Cirrus Logic, ATI Mach64, Matrox Millennium, Tseng ET4000/W32

How: [drivers.md](drivers.md)
