# gem4x86
#   make            the system for 32-bit PCs, XGEM, and the programs
#   make pc         build/pc/tos.elf    the kernel (Multiboot ELF, i386)
#   make xgem       its desktop (third_party/xgem)
#   make cpanel     the control panel and its modules
#   make image      build/gem4x86.img  a disk that starts by itself (docs/install.md)
#   make run        start that in a QEMU window
#   make test       all tests, in QEMU (tests/all.sh)
#   make pc64       build/pc64/tos.elf  the kernel in long mode; it has no desktop yet
#   make hosted     build/hosted/tos    the kernel as a Linux process, with ASan and UBSan
#
# Needs clang, lld, llvm, GNU make, Python 3 and the SDK (https://github.com/slaapliedje/tosx86-sdk) with its two
# libraries, built, in ../tosx86-sdk or where TOSX86_SDK says.

export TOSX86_SDK ?= $(abspath ../tosx86-sdk)
ifneq ($(MAKECMDGOALS),clean)
ifneq ($(words $(wildcard $(TOSX86_SDK)/build/i386/libgem.a $(TOSX86_SDK)/mintlib/include $(TOSX86_SDK)/gemlib/SRCFILES)),3)
$(error No SDK with its two libraries in $(TOSX86_SDK): get and build https://github.com/slaapliedje/tosx86-sdk there, or say where it is with TOSX86_SDK=...)
endif
endif

.DEFAULT_GOAL := all
.SECONDEXPANSION:

CC      := clang
LD      := ld.lld
QEMU    := qemu-system-i386
MARCH   ?= i386
WARN    := -Wall -Wextra -Werror -Wconversion -Wsign-conversion -Wshadow \
           -Wstrict-prototypes
CSTD    := -std=gnu11
INCS    := -Iinclude

CORE_SRC := kernel/main.c kernel/kprintf.c kernel/panic.c kernel/bios.c \
            kernel/vt52.c kernel/fbcon.c kernel/kbd.c kernel/bcon.c kernel/cookie.c kernel/disk.c kernel/cdfs.c kernel/cdimage.c \
            kernel/b2test.c kernel/sound.c kernel/random.c kernel/layouts.c
CORE_SRC += kernel/font8x16.c kernel/trap2.c
INCS     += -DFREE

# --- GEMDOS (bdos/, and gemdos/ between it and the kernel) ------------------------------
# With its own headers (bdos/fs.h) and a more tolerant dialect: type punning, and handlers called through long (*)().
GD_FILES  := bdos/mem bdos/exec bdos/fat bdos/dos gemdos/glue gemdos/proc gemdos/memprot gemdos/ufs gemdos/sockets gemdos/gate
GD_OBJ     = $(GD_FILES:%=build/$(1)/%.o)
GD_CFLAGS := -std=gnu99 -fcommon -fno-strict-aliasing -Ibdos -Wall -Wextra -Werror \
             -Wno-deprecated-non-prototype -Wno-knr-promoted-parameter -Wno-parentheses \
             -Wno-dangling-else -Wno-shift-op-parentheses -Wno-sign-compare \
             -Wno-unused-parameter -Wno-unused-but-set-variable \
             -Wno-unterminated-string-initialization -Wno-cast-function-type-mismatch

# --- PC back end ---------------------------------------------------------------
PC_CFLAGS := --target=i686-elf -march=$(MARCH) $(CSTD) $(WARN) $(INCS) \
             -ffreestanding -fno-pic -fno-stack-protector -fno-omit-frame-pointer \
             -mno-mmx -mno-sse -mno-80387 -O2 -g \
             -fsanitize=undefined -fno-sanitize=alignment -fsanitize-trap=undefined
PC_SRC    := $(CORE_SRC) kernel/string.c kernel/pckeys.c kernel/rawin.c arch/pc/pc.c arch/pc/cpu.c arch/pc/rtc.c arch/pc/sermouse.c arch/pc/joy.c arch/pc/pci.c arch/pc/ata.c arch/pc/atapi.c arch/pc/fdc.c arch/pc/ahci.c arch/pc/usb/usb.c arch/pc/usb/trackpad.c arch/pc/usb/gamepad.c arch/pc/usb/usbnet.c arch/pc/usb/usbaudio.c arch/pc/usb/uhci.c arch/pc/usb/ohci.c arch/pc/usb/ehci.c arch/pc/usb/xhci.c arch/pc/usb/storage.c $(addprefix arch/pc/snd/,snd.c sb.c cs423x.c gus.c mpu.c fm.c ac97.c es137x.c hda.c) $(addprefix arch/pc/net/,net.c inet.c clock.c remote.c e1000.c e100.c rtl8139.c rtl8169.c pcnet.c tulip.c el3.c ne2k.c nforce.c) arch/pc/report.c arch/pc/sensors.c arch/pc/gmux.c arch/pc/glide.c arch/pc/fb.c arch/pc/wc.c arch/pc/tdfx.c arch/pc/mmu.c arch/pc/v86.c arch/pc/vmio.c
PC_OBJ    := $(PC_SRC:%.c=build/pc/%.o) build/pc/arch/pc/boot.o build/pc/arch/pc/vesablob.o build/pc/arch/pc/isr.o \
             $(call GD_OBJ,pc) build/pc/kernel/aesboot.o build/pc/kernel/m68kblob.o build/pc/kernel/dosblob.o build/pc/kernel/winblob.o
# lwIP (third_party/lwip), as it came: only inet.c and it see its headers
LWIP      := third_party/lwip
LWIP_INC  := -Iarch/pc/net/lwip -isystem $(LWIP)/src/include
LWIP_SRC  := $(wildcard $(LWIP)/src/core/*.c $(LWIP)/src/core/ipv4/*.c $(LWIP)/src/netif/*.c)
PC_OBJ    += $(LWIP_SRC:%.c=build/pc/%.o)
build/pc/third_party/%.o build/pc/arch/pc/net/inet.o build/pc/arch/pc/net/clock.o: PC_CFLAGS += $(LWIP_INC)
build/pc64/third_party/%.o build/pc64/arch/pc/net/inet.o build/pc64/arch/pc/net/clock.o: PC64_CFLAGS += $(LWIP_INC)
build/pc/third_party/%.o: PC_CFLAGS += -w -fno-sanitize=all
build/pc64/third_party/%.o: PC64_CFLAGS += -w -fno-sanitize=all
PC_GD  := --target=i686-elf -march=$(MARCH) $(GD_CFLAGS) -ffreestanding -fno-pic \
             -fno-stack-protector -fno-omit-frame-pointer -mno-mmx -mno-sse -mno-80387 -O2 -g \
             -fsanitize=undefined -fno-sanitize=alignment -fsanitize-trap=undefined -fno-sanitize=function
PC_ASFLAGS := --target=i686-elf -march=$(MARCH)

# --- PC back end in long mode (x32) ------------------------------------------------
# The x32 ABI: 64-bit code and registers, ILP32 (int, long and pointers are 32
# bits), so every structure and the application API stay as on i386. No red
# zone in the kernel (interrupts push onto the interrupted stack), no SSE.
X32       := --target=x86_64-unknown-linux-gnux32
PC64_CFLAGS := $(X32) $(CSTD) $(WARN) $(INCS) -ffreestanding -fno-pic -fno-stack-protector \
               -fno-omit-frame-pointer -mno-red-zone -mno-mmx -mno-sse -mno-80387 -O2 -g \
               -fsanitize=undefined -fno-sanitize=alignment -fsanitize-trap=undefined
PC64_GD  := $(X32) $(GD_CFLAGS) -ffreestanding -fno-pic -fno-stack-protector \
               -fno-omit-frame-pointer -mno-red-zone -mno-mmx -mno-sse -mno-80387 -O2 -g \
               -fsanitize=undefined -fno-sanitize=alignment -fsanitize-trap=undefined -fno-sanitize=function
PC64_ASFLAGS := $(X32)
PC64_OBJ  := $(subst build/pc/,build/pc64/,$(PC_OBJ))

# --- Hosted back end -----------------------------------------------------------
HOST_CFLAGS := -m32 $(CSTD) $(WARN) $(INCS) -O1 -g -fno-omit-frame-pointer \
               -fsanitize=address,undefined -fno-sanitize-recover=undefined
HOST_SRC    := $(CORE_SRC) arch/hosted/hosted.c arch/hosted/noinet.c
HOST_OBJ    := $(HOST_SRC:%.c=build/hosted/%.o) build/hosted/arch/hosted/gate.o \
               $(call GD_OBJ,hosted) build/hosted/kernel/aesboot.o build/hosted/kernel/m68kblob.o build/hosted/kernel/dosblob.o
# GEMDOS switches stacks (Pexec, Pterm, setjmp) behind ASan's back: no
# stack instrumentation there; heap and globals are still checked.
# GEMDOS globals that libc also defines are renamed (libc must keep its time()).
# NORETURN is empty here (fs.h), so code after panic() looks reachable.
HOST_GD  := -m32 $(GD_CFLAGS) -DHOSTED -ffreestanding -O1 -g -fno-omit-frame-pointer \
               -Dtime=gd_time -Dlog=gd_log -Dlog2=gd_log2 -Dadvance=gd_advance -D__assert=gd_assert \
               -Wno-return-type \
               -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-sanitize=function \
               -mllvm -asan-stack=0

# --- SDK: mintlib and gemlib (sdk/sdk.mk) ------------------------------------------
include sdk/sdk.mk
include m68k/m68k.mk
include dos/dos.mk
include win/win.mk

# --- Programs (.PRG for gem4x86) -------------------------------------------------
# Linked at 0 with their relocations kept; tools/elf2prg.py writes the PRG.
# build/apps for the i386 kernels (pc, hosted), build/apps64 for pc64 (x32;
# their own PRG magic, so neither kernel loads the other's programs).
APP_NAMES  := HELLO SHELL VMOUSE SPAWN SIGTEST UFSTEST MTTEST MEMTEST
APP_ACCS   := ACCTEST
APP_CFLAGS := --target=i686-elf -march=$(MARCH) $(CSTD) $(WARN) -Iinclude -Iapps/lib \
              -ffreestanding -fno-pic -fno-stack-protector -mno-mmx -mno-sse -mno-80387 -Os -g
APP64_CFLAGS := $(X32) $(CSTD) $(WARN) -Iinclude -Iapps/lib \
              -ffreestanding -fno-pic -fno-stack-protector -mno-mmx -mno-sse -mno-80387 -Os -g
APPS       := $(APP_NAMES:%=build/apps/%.PRG) $(APP_ACCS:%=build/apps/%.ACC)
APPS64     := $(APP_NAMES:%=build/apps64/%.PRG) $(APP_ACCS:%=build/apps64/%.ACC)
APPS       += $(SDK_APP_NAMES:%=build/apps/%.PRG)
APPS64     += $(SDK_APP_NAMES:%=build/apps64/%.PRG)

# $(1) build directory, $(2) C flags, $(3) assembler flags, $(4) crt0 source,
# $(5) linker emulation
define APP_RULES
$(1)/%.o: apps/%.c
	@mkdir -p $$(dir $$@)
	$$(CC) $$($(2)) -MMD -c $$< -o $$@

$(1)/%.o: apps/%.S
	@mkdir -p $$(dir $$@)
	$$(CC) $(3) -c $$< -o $$@

$(1)/lib/crt0.o: apps/lib/$(4)
	@mkdir -p $$(dir $$@)
	$$(CC) $(3) -c $$< -o $$@

$(1)/%.elf:
	$$(LD) -m $(5) -T apps/prg.ld --emit-relocs -nostdlib -o $$@ $$(filter %.o,$$^)

$(1)/%.PRG: $(1)/%.elf tools/elf2prg.py
	python3 tools/elf2prg.py $$< $$@

$(1)/%.ACC: $(1)/%.elf tools/elf2prg.py
	python3 tools/elf2prg.py $$< $$@
endef
# HELLO.elf: build/apps/hello/hello.o and the library
define APP_DEP
$(1)/$(2).elf: $(1)/$(3)/$(3).o $(1)/lib/crt0.o $(1)/lib/libc.o $(1)/lib/aes.o apps/prg.ld
endef
$(foreach d,build/apps build/apps64,$(foreach a,$(APP_NAMES) $(APP_ACCS),\
	$(eval $(call APP_DEP,$(d),$(a),$(shell echo $(a) | tr A-Z a-z)))))
$(eval $(call APP_RULES,build/apps,APP_CFLAGS,--target=i686-elf -march=$(MARCH),crt0.S,elf_i386))
$(eval $(call APP_RULES,build/apps64,APP64_CFLAGS,$(X32),crt0_x32.S,elf32_x86_64))

.PHONY: all pc pc64 hosted apps apps64 xgem image iso run run64 test clean
all: pc xgem apps cpanel cdimage gotek
apps: $(APPS)
apps64: $(APPS64)

pc: build/pc/tos.elf
pc64: build/pc64/tos.elf
hosted: build/hosted/tos

build/hosted/bdos/%.o: bdos/%.c
	@mkdir -p $(dir $@)
	$(CC) $(HOST_GD) -MMD -c $< -o $@

build/hosted/gemdos/%.o: gemdos/%.c
	@mkdir -p $(dir $@)
	$(CC) $(HOST_GD) -MMD -c $< -o $@

build/hosted/gen/%.o: build/gen/%.c
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -c $< -o $@

# --- the PC rules, once per PC back end -------------------------------------------
# $(1) build directory (pc, pc64), $(2) C flags, $(3) flags for GEMDOS,
# $(4) assembler flags
define PC_RULES
build/$(1)/bdos/%.o: bdos/%.c
	@mkdir -p $$(dir $$@)
	$$(CC) $$($(3)) -MMD -c $$< -o $$@

build/$(1)/gemdos/%.o: gemdos/%.c
	@mkdir -p $$(dir $$@)
	$$(CC) $$($(3)) -MMD -c $$< -o $$@

build/$(1)/%.o: %.c
	@mkdir -p $$(dir $$@)
	$$(CC) $$($(2)) -MMD -c $$< -o $$@

build/$(1)/gen/%.o: build/gen/%.c
	@mkdir -p $$(dir $$@)
	$$(CC) $$($(2)) -c $$< -o $$@

build/$(1)/%.o: %.S
	@mkdir -p $$(dir $$@)
	$$(CC) $$($(4)) -c $$< -o $$@
endef
$(eval $(call PC_RULES,pc,PC_CFLAGS,PC_GD,PC_ASFLAGS))
$(eval $(call PC_RULES,pc64,PC64_CFLAGS,PC64_GD,PC64_ASFLAGS))

# The screen mode by the card's own BIOS: 32-bit and real-mode code of its own,
# linked at 0x10000, the same for both kernels (arch/pc/vesablob.S)
VESA_CC := $(CC) --target=i686-elf -march=i386 -std=gnu11 -Os -Wall -Wextra -Werror -Wno-int-to-pointer-cast -ffreestanding -fno-pic \
           -fno-stack-protector -fno-builtin -mno-mmx -mno-sse -mno-80387
build/gen/vesa.bin: arch/pc/vesa/vesa.c arch/pc/vesa/real.S arch/pc/vesa/vesa.ld
	@mkdir -p $(@D)
	$(VESA_CC) -c arch/pc/vesa/vesa.c -o build/gen/vesa.o
	$(VESA_CC) -c arch/pc/vesa/real.S -o build/gen/real.o
	$(LD) -m elf_i386 -T arch/pc/vesa/vesa.ld -nostdlib -o build/gen/vesa.elf build/gen/real.o build/gen/vesa.o
	llvm-objcopy -O binary build/gen/vesa.elf $@
build/pc/arch/pc/vesablob.o: arch/pc/vesablob.S build/gen/vesa.bin
	@mkdir -p $(@D)
	$(CC) $(PC_ASFLAGS) -DBLOBFILE='"build/gen/vesa.bin"' -c $< -o $@
build/pc64/arch/pc/vesablob.o: arch/pc/vesablob.S build/gen/vesa.bin
	@mkdir -p $(@D)
	$(CC) $(PC64_ASFLAGS) -DBLOBFILE='"build/gen/vesa.bin"' -c $< -o $@

build/pc/tos.elf: $(PC_OBJ) arch/pc/linker.ld
	$(LD) -m elf_i386 -T arch/pc/linker.ld -nostdlib -o $@ $(PC_OBJ)

# Long mode: the 64-bit versions of the assembly, under the i386 names
build/pc64/arch/pc/boot.o: arch/pc/boot64.S
	@mkdir -p $(@D)
	$(CC) $(PC64_ASFLAGS) -c $< -o $@
build/pc64/arch/pc/isr.o: arch/pc/isr64.S
	@mkdir -p $(@D)
	$(CC) $(PC64_ASFLAGS) -c $< -o $@
build/pc64/gemdos/gate.o: gemdos/gate64.S
	@mkdir -p $(@D)
	$(CC) $(PC64_ASFLAGS) -c $< -o $@

# Multiboot loaders (QEMU's -kernel, GRUB) take an i386 ELF; the code is
# what boot64.S makes of it. tos.x32.elf keeps the x86-64 machine type for
# the debugger and llvm-addr2line.
build/pc64/tos.x32.elf: $(PC64_OBJ) arch/pc/linker.ld
	$(LD) -m elf32_x86_64 -T arch/pc/linker.ld -nostdlib -o $@ $(PC64_OBJ)
build/pc64/tos.elf: build/pc64/tos.x32.elf
	llvm-objcopy -O elf32-i386 $< $@

build/hosted/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -MMD -c $< -o $@

build/hosted/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) -m32 -DHOSTED -c $< -o $@

build/hosted/tos: $(HOST_OBJ)
	$(CC) $(HOST_CFLAGS) -no-pie -o $@ $(HOST_OBJ)

build/pc/tos.iso: build/pc/tos.elf
	@rm -rf build/pc/iso && mkdir -p build/pc/iso/boot/grub
	cp $< build/pc/iso/boot/tos.elf
	printf 'set timeout=0\nmenuentry "gem4x86" {\n  multiboot /boot/tos.elf\n  boot\n}\n' \
		> build/pc/iso/boot/grub/grub.cfg
	grub-mkrescue -o $@ build/pc/iso 2>/dev/null
iso: build/pc/tos.iso

# build/gem4x86.img: a disk that starts by itself, for a PC with a BIOS (docs/install.md) or QEMU
image: pc xgem apps cpanel cdimage gotek
	tools/mkimage.sh build/gem4x86.img

run: image
	$(QEMU) -m 64 -rtc base=localtime -drive file=build/gem4x86.img,format=raw,if=ide \
		-device intel-hda -device hda-output -netdev user,id=n -device rtl8139,netdev=n

test: all test-m68k-build
	tests/all.sh

# --- the desktop: XGEM is the AES, the VDI and the desktop ---------------------------
export XGEM := $(CURDIR)/third_party/xgem
xgem:
	PATH=$(TOSX86_SDK)/bin:$$PATH $(MAKE) -C $(XGEM) pc

clean:
	rm -rf build

-include $(PC_OBJ:.o=.d) $(PC64_OBJ:.o=.d) $(HOST_OBJ:.o=.d) $(wildcard build/apps/*/*.d build/apps64/*/*.d)

.PHONY: test-cd test-cdimage
test-net: pc pc64 apps apps64
	@r=0; for n in e1000 rtl8139 pcnet i82559er ne2k_pci; do echo "-- $$n"; NET=$$n tests/net.sh i386 || r=1; done; tests/net.sh x32 && exit $$r

test-cd: pc pc64 apps apps64
	@tests/cd.sh i386; a=$$?; tests/cd.sh x32 && exit $$a

test-cdimage: pc pc64 apps apps64
	@tests/cdimage.sh i386; a=$$?; tests/cdimage.sh x32 && exit $$a

.PHONY: test-floppy
test-floppy: pc pc64 apps apps64
	@tests/floppy.sh i386; a=$$?; tests/floppy.sh x32 && exit $$a

# the browser for a Gotek's USB stick, built with the SDK
.PHONY: cdimage
cdimage: build/cdimage/CDIMAGE.PRG build/cdimage/CDIMAGE.ACC
build/cdimage/CDIMAGE.PRG: apps/cdimage/cdimage.c include/tos/cdimage.h
	@mkdir -p $(@D)
	PATH=$(TOSX86_SDK)/bin:$$PATH i386-tos-gcc -O2 -Wall -o $@ apps/cdimage/cdimage.c -lgem
build/cdimage/CDIMAGE.ACC: apps/cdimage/cdimage.c include/tos/cdimage.h
	@mkdir -p $(@D)
	PATH=$(TOSX86_SDK)/bin:$$PATH i386-tos-gcc -O2 -Wall -DACC -o $@ apps/cdimage/cdimage.c -lgem

# the control panel: gem4xe's source with apps/cpanel's host
.PHONY: cpanel test-cpanel test-gemdos
test-gemdos: pc apps
	@tests/gemdos.sh
cpanel:
	apps/cpanel/build.sh
test-cpanel: pc apps
	@tests/cpanel.sh

.PHONY: games test-games
games: build/games/GAMES.APP
# (its encrypted connections are Manx's, https://github.com/slaapliedje/manx, whose sources are compiled along)
MANX ?= $(abspath ../manx-tosx86)
GAMES := games match qr signin json gog start router
GMANX := $(patsubst $(MANX)/%.c,build/games/manx/%.o,$(wildcard $(MANX)/net/*.c $(MANX)/tls/*.c) $(MANX)/os/mem.c $(MANX)/os/os_files.c $(MANX)/os/config.c $(wildcard $(MANX)/os/tosx86/*.c))
GINC  := -I$(MANX)/os -I$(MANX)/net -I$(MANX)/tls -I$(MANX)/third_party/bearssl/inc
GCC   := PATH=$(TOSX86_SDK)/bin:$$PATH i386-tos-gcc -O2
build/games/manx/%.o: $(MANX)/%.c
	@mkdir -p $(@D)
	$(GCC) -std=gnu99 -w -Wno-int-conversion -DMANX_TOS -DMANX_NO_C68K=1 -DMANX_BIG -DMANX_TLS13 -DMANX_VERSION='"0"' $(GINC) -c -o $@ $<
build/games/GAMES.APP build/games/TGAMES.APP: $(GAMES:%=apps/games/%.c) dos/seal.c dos/seal.h $(wildcard apps/games/*.h) include/tos/glide.h include/tos/netinfo.h $(GMANX)
	@mkdir -p $(@D)
	$(GCC) -Wall $(if $(findstring TGAMES,$@),-DTEST) $(GINC) -o $@ $(GAMES:%=apps/games/%.c) dos/seal.c $(GMANX) $(MANX)/build/tosx86/libbearssl.a -lgem -lm
test-games: pc apps
	@tests/games.sh
.PHONY: test-ipx
test-ipx: pc apps
	@tests/ipx.sh
.PHONY: gotek test-gotek
gotek: build/gotek/GOTEK.APP
build/gotek/GOTEK.APP: apps/gotek/gotek.c apps/gotek/stick.c apps/gotek/stick.h
	@mkdir -p $(@D)
	PATH=$(TOSX86_SDK)/bin:$$PATH i386-tos-gcc -O2 -Wall -Wno-pointer-sign -o $@ apps/gotek/gotek.c apps/gotek/stick.c -lgem
test-gotek: pc apps
	@tests/gotek.sh

.PHONY: test-xgem
test-xgem: pc xgem apps
	tests/xgem.sh
