# XGEM - Copyright (C) 2026 Francis C Bullen
# SPDX-License-Identifier: GPL-2.0-or-later
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation; either version 2 of the License, or (at your
# option) any later version.  It is distributed WITHOUT ANY WARRANTY; see
# the file COPYING for details.
# XGEM - multitasking, multi-workspace AES + VDI + desktop for MiNT
#
#   make            build all three versions into dist/:
#                     dist/STE     ST, STe and Mega STe        (68000)
#                     dist/TT      TT030                       (68030)
#                     dist/FALCON  Falcon030                   (68030)
#                   each with XGEM.PRG, XDESK.APP, LAUNCH.PRG, XCLOCK.APP
#                   (desktop clock), XGEMPREF.APP (preferences), XGEM.CNF,
#                   README.TXT and AUTO\BOOTC.PRG - install the one for
#                   your machine
#   make ste | tt | falcon     just one of them
#   make hostcheck  syntax-check every C file, all three versions, with the
#                   native compiler
#   make hosttest   build and run the BLiTTER-emulation and screen-band tests
#   make themeshots host previews of every theme (build/shots/*.png)
#
# Needs the MiNT cross toolchain (m68k-atari-mint-gcc).  Install layout is
# 8.3 throughout.

CROSS   ?= m68k-atari-mint-
CC      := $(CROSS)gcc
HOSTCC  ?= gcc
BASEFLAGS := -Os -fomit-frame-pointer -Wall -Iinclude -Isrc
LDFLAGS := -s

# Themes (TOS 4, TOS 2, MagiC, AmigaOS 1.3, AmigaOS 2.0, chosen per
# workspace).  On by default; "make THEMES=0" builds a smaller XGEM that
# always looks like TOS 4.
THEMES  ?= 1
ifeq ($(THEMES),1)
BASEFLAGS += -DXGEM_THEMES
endif

# Amiga-style draggable screens on the STe (each workspace keeps its own
# resolution and palette; Timer B switches at the split line).  On by
# default in the STe version; "make SCREENDRAG=0" leaves them out.  (The
# TT and Falcon cannot reload the video address mid-frame.)
SCREENDRAG ?= 1
ifeq ($(SCREENDRAG),1)
DRAGFLAG := -DXGEM_DRAG
endif

# per-version CPU and machine
CFLAGS_ste    := $(BASEFLAGS) -m68000 $(DRAGFLAG)
CFLAGS_tt     := $(BASEFLAGS) -m68030 -DXGEM_TT
CFLAGS_falcon := $(BASEFLAGS) -m68030 -DXGEM_FALCON
DIST_ste      := dist/STE
DIST_tt       := dist/TT
DIST_falcon   := dist/FALCON

XGEM_SRC := traps klib vdi_blit vdi_rast vdi_prim vdi_text vdi_scr vdi_main ste \
            aes_vdi aes_core aes_wind aes_objc aes_form aes_menu aes_rsrc aes_wall aes_theme aes_srv
VARIANTS := ste tt falcon

all: $(VARIANTS)

build/setflags: tools/setflags.c
	mkdir -p build
	$(HOSTCC) -O2 -o $@ $<

# Own start-up code instead of MiNTLib's: no library is linked at all, the
# TPA is shrunk to exactly what the program needs.  crt0.o must come first.
LIBS    := -lgcc

# $(1) = variant
define VARIANT
B_$(1) := build/$(1)
XOBJ_$(1) := $$(addprefix build/$(1)/, $$(addsuffix .o, $$(XGEM_SRC)))
CRT_$(1)  := build/$(1)/crt0.o build/$(1)/crt.o
LINK_$(1) := $$(CC) $$(CFLAGS_$(1)) $$(LDFLAGS) -nostdlib -nostartfiles

build/$(1)/%.o: src/%.c src/*.h include/*.h
	@mkdir -p build/$(1)
	$$(CC) $$(CFLAGS_$(1)) -c $$< -o $$@
build/$(1)/%.o: src/%.S
	@mkdir -p build/$(1)
	$$(CC) $$(CFLAGS_$(1)) -c $$< -o $$@
build/$(1)/%.o: desk/%.c desk/*.h include/*.h
	@mkdir -p build/$(1)
	$$(CC) $$(CFLAGS_$(1)) -Idesk -c $$< -o $$@
build/$(1)/crt0.o: crt/crt0.S
	@mkdir -p build/$(1)
	$$(CC) $$(CFLAGS_$(1)) -c $$< -o $$@
build/$(1)/crt.o: crt/crt.c
	@mkdir -p build/$(1)
	$$(CC) $$(CFLAGS_$(1)) -fno-builtin -c $$< -o $$@

build/$(1)/XGEM.PRG: $$(CRT_$(1)) $$(XOBJ_$(1)) build/setflags
	$$(LINK_$(1)) -o $$@ $$(CRT_$(1)) $$(XOBJ_$(1)) $$(LIBS)
	build/setflags $$@ global
build/$(1)/XDESK.APP: $$(CRT_$(1)) build/$(1)/xdesk.o build/$(1)/gembind.o
	$$(LINK_$(1)) -o $$@ $$(CRT_$(1)) build/$(1)/xdesk.o build/$(1)/gembind.o $$(LIBS)
build/$(1)/LAUNCH.PRG: $$(CRT_$(1)) build/$(1)/launch.o build/$(1)/gembind.o
	$$(LINK_$(1)) -o $$@ $$(CRT_$(1)) build/$(1)/launch.o build/$(1)/gembind.o $$(LIBS)
build/$(1)/XCLOCK.APP: $$(CRT_$(1)) build/$(1)/xclock.o build/$(1)/gembind.o
	$$(LINK_$(1)) -o $$@ $$(CRT_$(1)) build/$(1)/xclock.o build/$(1)/gembind.o $$(LIBS)
build/$(1)/XGEMPREF.APP: $$(CRT_$(1)) build/$(1)/xgempref.o build/$(1)/gembind.o
	$$(LINK_$(1)) -o $$@ $$(CRT_$(1)) build/$(1)/xgempref.o build/$(1)/gembind.o $$(LIBS)

$(1): build/$(1)/XGEM.PRG build/$(1)/XDESK.APP build/$(1)/LAUNCH.PRG build/$(1)/XCLOCK.APP build/$(1)/XGEMPREF.APP
	mkdir -p $$(DIST_$(1))/XGEM $$(DIST_$(1))/AUTO
	cp build/$(1)/XGEM.PRG build/$(1)/XDESK.APP build/$(1)/LAUNCH.PRG \
	   build/$(1)/XCLOCK.APP build/$(1)/XGEMPREF.APP $$(DIST_$(1))/XGEM/
	sed -E -e '/^#@(ste|tt|falcon)( |$$$$)/{/^#@$(1)( |$$$$)/!d;}' -e 's/^#@$(1) ?//' cnf/XGEM.CNF > $$(DIST_$(1))/XGEM/XGEM.CNF
	cp cnf/MINT.CNF $$(DIST_$(1))/MINT_ADD.CNF
	cp README.md $$(DIST_$(1))/XGEM/README.TXT
	cp COPYING $$(DIST_$(1))/XGEM/COPYING
	python3 tools/bootc/mkbootc.py $$(DIST_$(1))/AUTO/BOOTC.PRG
endef
$(foreach v,$(VARIANTS),$(eval $(call VARIANT,$(v))))

# The PC version, for gem4x86, with its SDK's compiler
# (https://github.com/slaapliedje/tosx86-sdk) in the PATH: make pc
PCCC     ?= i386-tos-gcc
PCFLAGS  := $(BASEFLAGS) -DXGEM_PC -fno-strict-aliasing -Wno-int-conversion -Wno-pointer-sign
PC_OBJ   := $(addprefix build/pc/, $(addsuffix .o, $(filter-out traps,$(XGEM_SRC)) pc pcfont pc_fsel))
PC_APPS  := XDESK.APP LAUNCH.PRG XCLOCK.APP XGEMPREF.APP STATUS.ACC
build/pc/%.o: src/%.c src/*.h include/*.h
	@mkdir -p build/pc
	$(PCCC) $(PCFLAGS) -c $< -o $@
build/pc/%.o: desk/%.c desk/*.h include/*.h
	@mkdir -p build/pc
	$(PCCC) $(PCFLAGS) -Idesk -c $< -o $@
dist/PC/XGEM/XGEM.PRG: $(PC_OBJ)
	@mkdir -p dist/PC/XGEM
	$(PCCC) --global --keep-elf -o $@ $^
dist/PC/XGEM/XDESK.APP: build/pc/xdesk.o build/pc/gembind.o
dist/PC/XGEM/LAUNCH.PRG: build/pc/launch.o build/pc/gembind.o
dist/PC/XGEM/XCLOCK.APP: build/pc/xclock.o build/pc/gembind.o
dist/PC/XGEM/XGEMPREF.APP: build/pc/xgempref.o build/pc/gembind.o
dist/PC/XGEM/STATUS.ACC: build/pc/status.o build/pc/gembind.o
$(PC_APPS:%=dist/PC/XGEM/%):
	@mkdir -p dist/PC/XGEM
	$(PCCC) -o $@ $^
pc: dist/PC/XGEM/XGEM.PRG $(PC_APPS:%=dist/PC/XGEM/%)
.PHONY: pc

# the configuration file each version installs (no cross compiler needed)
cnfs:
	@for v in $(VARIANTS); do \
	  sed -E -e "/^#@(ste|tt|falcon)( |\$$)/{/^#@$$v( |\$$)/!d;}" -e "s/^#@$$v ?//" cnf/XGEM.CNF > build/XGEM_$$v.CNF; \
	done; echo "cnfs: build/XGEM_ste.CNF build/XGEM_tt.CNF build/XGEM_falcon.CNF"

dist: all

hostcheck:
	@for v in "-DXGEM_DRAG" "-DXGEM_TT" "-DXGEM_FALCON"; do \
	  for f in src/*.c desk/*.c crt/crt.c; do \
	    $(HOSTCC) -fsyntax-only -Wall -Wextra -Wno-unused-parameter -DXGEM_THEMES $$v \
	      -Iinclude -Ihoststub -Isrc -Idesk $$f || exit 1; done; done; echo "hostcheck: ok (STe, TT, Falcon)"

hosttest:
	mkdir -p build
	$(HOSTCC) -O1 -w -Iinclude -Ihoststub -Isrc tests/blittest.c \
	  src/vdi_blit.c src/vdi_rast.c src/klib.c -o build/blittest
	build/blittest 1 && build/blittest 2 && build/blittest 4 && build/blittest 1 2 && build/blittest 8
	$(HOSTCC) -O1 -w -no-pie -DXGEM_DRAG -Iinclude -Ihoststub -Isrc tests/bandtest.c src/klib.c \
	  -o build/bandtest -Wl,--unresolved-symbols=ignore-all
	build/bandtest
	$(HOSTCC) -O1 -w -no-pie -DXGEM_FALCON -Iinclude -Ihoststub -Isrc tests/tctest.c \
	  src/vdi_blit.c src/klib.c -o build/tctest -Wl,--unresolved-symbols=ignore-all
	build/tctest

# Host previews of every theme in low, medium and 640x200 mono, drawn by
# the real VDI and AES code (build/shots/*.png).  Needs Python 3 + Pillow.
themeshots:
	mkdir -p build/shots
	python3 tests/mkfont.py tests/hostfont.h
	for v in "" "-DXGEM_TT" "-DXGEM_FALCON"; do \
	  $(HOSTCC) -O1 -w -DXGEM_THEMES $$v -Iinclude -Ihoststub -Isrc -Itests tests/themeshot.c \
	    src/aes_core.c src/aes_wind.c src/aes_objc.c src/aes_menu.c src/aes_theme.c src/aes_vdi.c \
	    src/aes_form.c src/vdi_main.c src/vdi_prim.c src/vdi_rast.c src/vdi_blit.c src/vdi_text.c \
	    src/vdi_scr.c src/klib.c src/ste.c desk/gembind.c -Idesk -o build/themeshot -Wl,--unresolved-symbols=ignore-all && \
	  build/themeshot build/shots || exit 1; done
	python3 -c "import glob; from PIL import Image; [Image.open(f).save(f[:-3]+'png') for f in glob.glob('build/shots/*.ppm')]"

clean:
	rm -rf build dist

.PHONY: all dist $(VARIANTS) cnfs hostcheck hosttest themeshots clean
