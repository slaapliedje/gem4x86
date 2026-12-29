# The 68k runner (m68k/run68k.c): a native program that runs 0x601A programs
# on Musashi, a 68030 in C (MIT licence), in third_party/musashi.
# carry it as data (kernel/m68kblob.S), so it needs no file on the disk.
MUSASHI ?= third_party/musashi

# M68K_EXTRA=-DTRACE_TRAPS prints a program's first traps on the console
M68K_DEFS := $(M68K_EXTRA) -DMUSASHI_CNF='"musashi.h"' -Im68k -Ibuild/gen/m68k -isystem $(MUSASHI)

build/gen/m68k/m68kops.h: $(MUSASHI)/m68kmake.c $(MUSASHI)/m68k_in.c
	@mkdir -p $(@D)
	cc -w -O1 -o $(@D)/m68kmake $<
	cd $(@D) && ./m68kmake . $(abspath $(MUSASHI))/m68k_in.c >/dev/null
build/gen/m68k/m68kops.c: build/gen/m68k/m68kops.h ;

# $(1) i386 or x32
define M68K_RULES
M68K_OBJ_$(1) := $$(addprefix build/m68k/$(1)/,run68k.o arena.o bridge.o gem.o linea.o hooks.o stscreen.o stvdi.o card.o math.o fpu.o fonts.o m68kcpu.o m68kops.o softfloat.o)
build/m68k/$(1)/%.o: m68k/%.c build/gen/m68k/m68kops.h $(MINTLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) $(WARN) -Wno-sign-conversion -Wno-shadow $(M68K_DEFS) -fno-strict-aliasing -MMD -c $$< -o $$@
build/m68k/$(1)/%.o: $(MUSASHI)/%.c build/gen/m68k/m68kops.h m68k/musashi.h $(MINTLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) -w $(M68K_DEFS) -fno-strict-aliasing -MMD -c $$< -o $$@
build/m68k/$(1)/%.o: $(MUSASHI)/softfloat/%.c $(MINTLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) -w $(M68K_DEFS) -fno-strict-aliasing -MMD -c $$< -o $$@
build/m68k/$(1)/m68kops.o: build/gen/m68k/m68kops.c m68k/musashi.h
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) -w $(M68K_DEFS) -fno-strict-aliasing -MMD -c $$< -o $$@
build/m68k/$(1)/RUN68K.elf: $$(M68K_OBJ_$(1)) build/sdk/$(1)/crt0.o build/sdk/$(1)/libc.a build/sdk/$(1)/libgem.a apps/prg.ld
	$$(call SDK_LINK,$(1))
build/m68k/$(1)/RUN68K.PRG: build/m68k/$(1)/RUN68K.elf tools/elf2prg.py
	python3 tools/elf2prg.py $$< $$@
endef
$(eval $(call M68K_RULES,i386))
$(eval $(call M68K_RULES,x32))
.SECONDARY: $(M68K_OBJ_i386) $(M68K_OBJ_x32)

# The kernels' copy: build/<back end>/kernel/m68kblob.o
build/pc/kernel/m68kblob.o build/hosted/kernel/m68kblob.o: build/%/kernel/m68kblob.o: kernel/m68kblob.S build/m68k/i386/RUN68K.PRG
	@mkdir -p $(@D)
	$(CC) --target=i686-elf -DBLOBFILE='"build/m68k/i386/RUN68K.PRG"' -c $< -o $@
build/pc64/kernel/m68kblob.o: kernel/m68kblob.S build/m68k/x32/RUN68K.PRG
	@mkdir -p $(@D)
	$(CC) $(X32) -DBLOBFILE='"build/m68k/x32/RUN68K.PRG"' -c $< -o $@

# 68k test programs, built with the Atari cross compiler (tests/m68k.sh)
M68K_CC ?= m68k-atari-mint-gcc
build/m68k/test/T68K.TOS: m68k/test/t68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -Wall -o $@ $<
build/m68k/test/FPU68K.TOS: m68k/test/fpu68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O1 -w -m68020-60 -o $@ $<
# the same source for the 68000 and native
build/m68k/test/GEM68K.PRG: m68k/test/gem68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -Wall -o $@ $< -lgem
build/m68k/test/LINE68K.PRG: m68k/test/line68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O1 -w -fomit-frame-pointer -o $@ $< -lgem
build/m68k/test/SCR68K.PRG: m68k/test/scr68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O1 -w -fomit-frame-pointer -o $@ $< -lgem
build/m68k/test/SPEC68K.PRG: m68k/test/spec68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O1 -w -fomit-frame-pointer -o $@ $< -lgem
build/m68k/test/HOOK68K.PRG: m68k/test/hook68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O1 -w -fomit-frame-pointer -o $@ $< -lgem
build/m68k/test/ACC68K.ACC: m68k/test/acc68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -Wall -o $@ $< -lgem
build/m68k/test/HI68K.PRG: m68k/test/hi68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -w -o $@ $< -lgem
build/m68k/test/MBAR68K.PRG: m68k/test/mbar68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -Wall -o $@ $< -lgem
build/m68k/test/BOMB68K.PRG: m68k/test/bomb68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -w -o $@ $< -lgem
build/m68k/test/GDOS68K.PRG: m68k/test/gdos68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -w -o $@ $< -lgem
build/m68k/test/TIMER68K.PRG: m68k/test/timer68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -w -o $@ $< -lgem
build/m68k/test/TIMERACC.ACC: m68k/test/timer68k.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -w -DACC -o $@ $< -lgem
build/m68k/test/SND68K.PRG: apps/sndtest/sndtest.c
	@mkdir -p $(@D)
	$(M68K_CC) -O2 -w -o $@ $<
define GEM68K_NATIVE
build/m68k/$(1)/gdos68k.o: m68k/test/gdos68k.c $(MINTLIB_GEN) $(GEMLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) -w -c $$< -o $$@
build/m68k/$(1)/GDOSX86.elf: build/m68k/$(1)/gdos68k.o build/sdk/$(1)/crt0.o build/sdk/$(1)/libc.a build/sdk/$(1)/libgem.a apps/prg.ld
	$$(call SDK_LINK,$(1))
build/m68k/$(1)/GDOSX86.PRG: build/m68k/$(1)/GDOSX86.elf tools/elf2prg.py
	python3 tools/elf2prg.py $$< $$@
build/m68k/$(1)/gem68k.o: m68k/test/gem68k.c $(MINTLIB_GEN) $(GEMLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) -Wall -c $$< -o $$@
build/m68k/$(1)/GEMX86.elf: build/m68k/$(1)/gem68k.o build/sdk/$(1)/crt0.o build/sdk/$(1)/libc.a build/sdk/$(1)/libgem.a apps/prg.ld
	$$(call SDK_LINK,$(1))
build/m68k/$(1)/GEMX86.PRG: build/m68k/$(1)/GEMX86.elf tools/elf2prg.py
	python3 tools/elf2prg.py $$< $$@
endef
$(eval $(call GEM68K_NATIVE,i386))
$(eval $(call GEM68K_NATIVE,x32))
.PHONY: test-m68k-build test-m68k
test-m68k-build: pc pc64 apps apps64 build/m68k/test/T68K.TOS build/m68k/test/FPU68K.TOS \
           build/m68k/test/LINE68K.PRG build/m68k/test/HOOK68K.PRG build/m68k/test/SCR68K.PRG build/m68k/test/SPEC68K.PRG build/m68k/test/ACC68K.ACC \
           build/m68k/test/GEM68K.PRG build/m68k/i386/GEMX86.PRG build/m68k/x32/GEMX86.PRG \
           build/m68k/test/TIMER68K.PRG build/m68k/test/TIMERACC.ACC build/m68k/test/MBAR68K.PRG build/m68k/test/BOMB68K.PRG build/m68k/test/HI68K.PRG build/m68k/test/GDOS68K.PRG build/m68k/i386/GDOSX86.PRG build/m68k/x32/GDOSX86.PRG \
           $(if $(wildcard $(XGDOS)/src/main.c),xgdos)
test-m68k: test-m68k-build
	tests/m68k.sh i386
	tests/m68k.sh x32

-include $(wildcard build/m68k/*/*.d)

# FAT16 and FAT32 partitions on a second disk (tests/fat.sh)
.PHONY: test-fat
test-fat: all
	M68K_CC=$(M68K_CC) tests/fat.sh i386
	M68K_CC=$(M68K_CC) tests/fat.sh i386 sata
	M68K_CC=$(M68K_CC) tests/fat.sh x32 sata

# USB keyboards and mice on every kind of controller (tests/usb.py)
.PHONY: test-usb
test-usb: all
	python3 tests/usb.py
	X32=1 python3 tests/usb.py uhci-hub ohci ehci xhci-hub xhci-gem
	python3 tests/sermouse.py
	X32=1 python3 tests/sermouse.py

# Every sound card QEMU has, recorded and measured (tests/sound.py)
.PHONY: test-sound
test-sound: all build/m68k/test/SND68K.PRG
	python3 tests/sound.py
	X32=1 python3 tests/sound.py
	M68K=1 python3 tests/sound.py hda
	M68K=1 X32=1 python3 tests/sound.py sb16

# Started from a USB stick, on every kind of controller (tests/stick.py)
.PHONY: test-stick
test-stick: all
	python3 tests/stick.py
	X32=1 python3 tests/stick.py uhci ohci ehci xhci-hub plain

# An image for a real USB stick, disk or CF card: starts the desktop
.PHONY: stick
stick: pc apps
	tests/mkdisk.sh build/tos-stick.img build/apps
	-MTOOLS_SKIP_CHECK=1 mdel -i build/tos-stick.img@@1048576 ::HELLO.TXT ::TEST.BAT ::SCRATCH.BIN
	python3 tools/mkboot.py build/tos-stick.img build/pc/tos.elf "gem $(WORDS)"

# The same for a PC that is to be worked from here (tools/remote.py): the remote link with this checkout's key, and
# the hardware report in C:\HWINFO.TXT. IP=A.B.C.D: a fixed address instead of DHCP.
.PHONY: card test-remote
remote.key:
	@umask 077; python3 -c 'import os; print(os.urandom(16).hex())' > remote.key

card: pc apps remote.key
	PLAIN=1 tests/mkdisk.sh build/tos-card.img build/apps
	@python3 tools/mkboot.py build/tos-card.img build/pc/tos.elf "gem report remote=$$(cat remote.key) $(if $(IP),ip=$(IP)) $(WORDS)"

test-remote: all
	python3 tests/remote.py
	X32=1 python3 tests/remote.py e1000 rtl8139 kernel
