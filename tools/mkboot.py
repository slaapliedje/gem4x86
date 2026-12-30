#!/usr/bin/env python3
"""mkboot.py IMAGE KERNEL "BOOT WORDS" [MODE]: make a disk image from tests/mkdisk.sh start gem4x86 on
a PC with a BIOS. GRUB goes into the gap before the first partition, the kernel and grub.cfg into
C:\\BOOT. No root needed. MODE is GRUB's gfxpayload; by default the kernel sets the mode itself (fb=WxHxD).

The image can be written to a real disk, CF card or USB stick as it is (it replaces everything there).
It gets an id, and the kernel makes the disk with that id C: (bootid=)."""
import os, shutil, struct, subprocess, sys, tempfile

img, kernel, words = sys.argv[1:4]
mode = sys.argv[4] if len(sys.argv) > 4 else "text"
G = "/usr/lib/grub/i386-pc"
env = dict(os.environ, MTOOLS_SKIP_CHECK="1")

d = bytearray(open(img, "rb").read(512))
start = struct.unpack("<I", d[0x1BE + 8:0x1BE + 12])[0]
fs = f"{img}@@{start * 512}"
with tempfile.TemporaryDirectory() as t:
    # GRUB's last steps before a kernel read and write CR4, to turn off paging extensions that a
    # BIOS never turned on. A 386 and the first 486s have no CR4 and reset there: leave it out.
    shutil.copytree(G, t + "/grub", ignore=shutil.ignore_patterns("*.img.bak"))
    m = bytearray(open(t + "/grub/relocator.mod", "rb").read())
    hits = 0
    for i in range(len(m) - 9):
        if m[i:i + 3] == b"\x0f\x20\xe0" and m[i + 6:i + 9] == b"\x0f\x22\xe0":  # mov %cr4,%eax; and $x,%eax; mov %eax,%cr4
            m[i:i + 9] = b"\x90" * 9
            hits += 1
    if not hits:
        print("mkboot.py: GRUB's CR4 code not found: this disk may not start on a 386 or an early 486")
    open(t + "/grub/relocator.mod", "wb").write(m)
    core = t + "/core.img"
    subprocess.run(["grub-mkimage", "-d", t + "/grub", "-O", "i386-pc", "-p", "(hd0,msdos1)/BOOT/GRUB", "-o", core, "biosdisk", "part_msdos",
                    "fat", "normal", "multiboot", "configfile", "echo", "boot", "loadenv", "test"], check=True)
    c = bytearray(open(core, "rb").read())
    c += bytes(-len(c) % 512)
    n = len(c) // 512
    if n > start - 1:
        sys.exit(f"GRUB needs {n} sectors before the partition, there are {start - 1}")
    # diskboot.img's block list: where the rest of it is, how long, and to which segment
    struct.pack_into("<QHH", c, 512 - 12, 2, n - 1, 0x820)
    b = bytearray(open(G + "/boot.img", "rb").read(512))
    diskid = struct.unpack("<I", d[0x1B8:0x1BC])[0] or struct.unpack("<I", os.urandom(4))[0] | 1
    struct.pack_into("<I", d, 0x1B8, diskid)
    b[0x1B8:0x200] = d[0x1B8:0x200]             # the disk's id and partitions
    struct.pack_into("<Q", b, 0x5C, 1)          # GRUB's own first sector
    b[0x64] = 0xFF                              # the drive the BIOS started from
    b[0x66:0x68] = b"\x90\x90"                  # and trust its number
    struct.pack_into("<I", b, 0x1BE, struct.unpack("<I", b[0x1BE:0x1C2])[0] | 0x80)        # active
    with open(img, "r+b") as f:
        f.write(b)
        f.write(c)
    with open(t + "/grub.cfg", "w") as f:
        # A new kernel from tools/remote.py is started once: the mark is taken away before it runs.
        # And "booting" is taken away by the kernel when it gets as far as the desktop (kernel/main.c): a start that
        # finds it still there takes the version before, once.
        f.write(f"""set timeout=0
set gfxpayload={mode}
set k=TOS.ELF
load_env -f /BOOT/GRUB/GRUBENV try_new booting
if [ "$try_new" = 1 ]; then
  set try_new=0
  save_env -f /BOOT/GRUB/GRUBENV try_new
  set k=TOSNEW.ELF
elif [ "$booting" = 1 -a -f /BOOT/TOSOLD.ELF ]; then
  set booting=0
  save_env -f /BOOT/GRUB/GRUBENV booting
  set k=TOSOLD.ELF
else
  set booting=1
  save_env -f /BOOT/GRUB/GRUBENV booting
fi
multiboot /BOOT/$k {words} bootid={diskid:08x}
boot
""")
    with open(t + "/grubenv", "wb") as f:
        f.write(b"# GRUB Environment Block\n".ljust(1024, b"#"))
    for a in (["mmd", "-i", fs, "::BOOT"], ["mmd", "-i", fs, "::BOOT/GRUB"]):
        subprocess.run(a, env=env, stderr=subprocess.DEVNULL)
    subprocess.run(["llvm-objcopy", "--strip-debug", kernel, t + "/tos.elf"], check=True)
    subprocess.run(["mcopy", "-o", "-i", fs, t + "/tos.elf", "::BOOT/TOS.ELF"], env=env, check=True)
    subprocess.run(["mcopy", "-o", "-i", fs, t + "/grub.cfg", "::BOOT/GRUB/GRUB.CFG"], env=env, check=True)
    subprocess.run(["mcopy", "-o", "-i", fs, t + "/grubenv", "::BOOT/GRUB/GRUBENV"], env=env, check=True)
print(f"{img}: GRUB {n} sectors, kernel {os.path.getsize(kernel) // 1024} KB")
