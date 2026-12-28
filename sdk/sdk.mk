# The gem4x86 SDK: mintlib (the C library) and gemlib (AES and VDI) built
# for both PC builds, from local worktrees on their `x86` branches:
#   build/sdk/i386/  crt0.o libc.a libgem.a   for the i386 kernels (pc, hosted)
#   build/sdk/x32/   the same for the long-mode kernel (pc64)
# Programs compile against $(MINTLIB)/include and $(GEMLIB) (see SDK_CFLAGS)
# and link with apps/prg.ld; tools/elf2prg.py makes the PRG.

MINTLIB ?= $(TOSX86_SDK)/mintlib
GEMLIB  ?= $(TOSX86_SDK)/gemlib
CLANG_INC := $(shell $(CC) -print-resource-dir)/include
# 64-bit division and the like for i386 (Apache-2.0 with LLVM exception)
RT_I386 := $(shell $(CC) -print-resource-dir)/lib/i386-pc-linux-gnu/libclang_rt.builtins.a

SDK_TARGET_i386 := --target=i686-elf -march=$(MARCH)
SDK_TARGET_x32  := $(X32)
SDK_EMUL_i386   := elf_i386
SDK_EMUL_x32    := elf32_x86_64
SDK_RT_i386     := $(RT_I386)
SDK_RT_x32      :=

# What a program needs: the SDK headers before clang's own (stddef, stdarg, float).
SDK_INCS   := -nostdinc -isystem $(MINTLIB)/include -isystem $(GEMLIB) -isystem $(CLANG_INC)
# -fgnu89-inline: mintlib's headers use GNU89 `extern inline' (as its own build does).
# __MINT__: m68k-atari-mint-gcc predefines it, and programs test it for MiNTLib's
# environment (RetroWP's main takes argv only then); mintlib's compiler.h defines it
# too, but only for files that include a libc header first.
SDK_CFLAGS  = $(SDK_TARGET_$(1)) $(SDK_INCS) -D__MINT__ -fgnu89-inline -fno-pic -fno-stack-protector -O2 -g

# The libraries are other people's code: their warnings are shown, not fatal.
SDK_LIBWARN := -Wall -Wno-unused -Wno-parentheses -Wno-pointer-sign -Wno-missing-braces

MINTLIB_SRC := $(shell python3 tools/mintlib-srcs.py $(MINTLIB)) x86/x86sys.c x86/itoa.c
MINTLIB_ASM := x86/trap.S x86/setjmp.S
GEMLIB_SRC  := $(shell python3 tools/makevar.py $(GEMLIB)/SRCFILES COBJS)

MINTLIB_GEN := $(MINTLIB)/include/features.h $(MINTLIB)/include/linker.h
GEMLIB_GEN  := $(GEMLIB)/mt_gem.h

# one after the other: a parallel make must not run the two at once
$(MINTLIB)/include/linker.h: $(MINTLIB)/include/linker.h.in $(MINTLIB)/configvars $(MINTLIB)/include/features.h
	$(MAKE) -s -C $(MINTLIB)/include linker.h
$(MINTLIB)/include/features.h: $(MINTLIB)/include/features.h.in $(MINTLIB)/configvars
	$(MAKE) -s -C $(MINTLIB)/include features.h
$(GEMLIB_GEN): $(GEMLIB)/mt_gem.h.in $(GEMLIB)/VERSION
	$(MAKE) -s -C $(GEMLIB) mt_gem.h

# $(1) i386 or x32
define SDK_RULES
build/sdk/$(1)/mintlib/%.o: $(MINTLIB)/%.c $(MINTLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) $(SDK_LIBWARN) -I$$(<D) -I$(MINTLIB) -I$(MINTLIB)/mintlib -I$(MINTLIB)/stdlib \
	  -DHAVE_CONFIG_H -D_LIBC -D_REENTRANT -DVERSION='"0.60.1"' \
	  $$(if $$(filter string/% x86/% stdlib/calloc.c,$$*.c),-ffreestanding -fno-builtin) -MMD -c $$< -o $$@
build/sdk/$(1)/mintlib/%.o: $(MINTLIB)/%.S
	@mkdir -p $$(@D)
	$$(CC) $(SDK_TARGET_$(1)) -c $$< -o $$@
build/sdk/$(1)/crt0.o: $(MINTLIB)/x86/crt0.S
	@mkdir -p $$(@D)
	$$(CC) $(SDK_TARGET_$(1)) -c $$< -o $$@
build/sdk/$(1)/libc.a: $(MINTLIB_SRC:%.c=build/sdk/$(1)/mintlib/%.o) $(MINTLIB_ASM:%.S=build/sdk/$(1)/mintlib/%.o)
	@rm -f $$@
	llvm-ar rcs $$@ $$^

build/sdk/$(1)/gemlib/%.o: $(GEMLIB)/%.c $(GEMLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) $(SDK_LIBWARN) -I$(GEMLIB) -MMD -c $$< -o $$@
build/sdk/$(1)/libgem.a: $(GEMLIB_SRC:%.c=build/sdk/$(1)/gemlib/%.o)
	@rm -f $$@
	llvm-ar rcs $$@ $$^

sdk-$(1): build/sdk/$(1)/crt0.o build/sdk/$(1)/libc.a build/sdk/$(1)/libgem.a
endef
$(eval $(call SDK_RULES,i386))
$(eval $(call SDK_RULES,x32))

# Link a program: $(1) i386 or x32, its objects in $^
SDK_LINK = $(LD) -m $(SDK_EMUL_$(1)) -T apps/prg.ld --emit-relocs -nostdlib -o $@ \
	build/sdk/$(1)/crt0.o $(filter-out %/crt0.o,$(filter %.o,$^)) \
	build/sdk/$(1)/libgem.a build/sdk/$(1)/libc.a $(SDK_RT_$(1))

# Our programs built with the SDK (one directory each under apps/, like the
# others); their PRGs go with the rest in build/apps and build/apps64.
SDK_APP_NAMES := LIBCTEST GTEST SNDTEST
# $(1) i386 or x32, $(2) the PRG directory, $(3) program name, $(4) its directory
define SDK_APP
build/sdk/$(1)/apps/$(4)/%.o: apps/$(4)/%.c $(MINTLIB_GEN) $(GEMLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) $(WARN) -MMD -c $$< -o $$@
$(2)/$(3).elf: $$(patsubst apps/%.c,build/sdk/$(1)/apps/%.o,$$(wildcard apps/$(4)/*.c)) \
		build/sdk/$(1)/crt0.o build/sdk/$(1)/libc.a build/sdk/$(1)/libgem.a apps/prg.ld
	@mkdir -p $$(@D)
	$$(call SDK_LINK,$(1))
endef
$(foreach a,$(SDK_APP_NAMES),$(eval $(call SDK_APP,i386,build/apps,$(a),$(shell echo $(a) | tr A-Z a-z))))
$(foreach a,$(SDK_APP_NAMES),$(eval $(call SDK_APP,x32,build/apps64,$(a),$(shell echo $(a) | tr A-Z a-z))))

# tests/vrand: a test's own program, not on every test disk
define VRAND_RULE
build/vrand/$(1)/vrand.o: tests/vrand/vrand.c $(MINTLIB_GEN) $(GEMLIB_GEN)
	@mkdir -p $$(@D)
	$$(CC) $$(call SDK_CFLAGS,$(1)) $(WARN) -MMD -c $$< -o $$@
build/vrand/$(1)/VRAND.elf: build/vrand/$(1)/vrand.o build/sdk/$(1)/crt0.o build/sdk/$(1)/libc.a build/sdk/$(1)/libgem.a apps/prg.ld
	$$(call SDK_LINK,$(1))
build/vrand/$(1)/prg/VRAND.PRG: build/vrand/$(1)/VRAND.elf tools/elf2prg.py
	@mkdir -p $$(@D)
	python3 tools/elf2prg.py $$< $$@
endef
$(eval $(call VRAND_RULE,i386))
$(eval $(call VRAND_RULE,x32))
vrand: build/vrand/i386/prg/VRAND.PRG build/vrand/x32/prg/VRAND.PRG

.PHONY: vrand sdk sdk-i386 sdk-x32
sdk: sdk-i386 sdk-x32
-include $(wildcard build/sdk/*/*/*.d build/sdk/*/*/*/*.d)
