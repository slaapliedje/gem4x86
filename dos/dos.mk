# The DOS runner (dos/rundos.c), carried by the i386 PC kernel (kernel/dosblob.S)
DOS_OBJ := $(addprefix build/dos/,rundos.o pcbios.o dos.o drives.o shell.o pad.o screen.o vga.o sound.o gus.o voodoo.o cdrom.o ipx.o seal.o opl.o mem.o dpmi.o cpu86.o font8x16.o)
build/dos/%.o: dos/%.c $(MINTLIB_GEN)
	@mkdir -p $(@D)
	$(CC) $(call SDK_CFLAGS,i386) $(WARN) $(DOS_EXTRA) -Wno-sign-conversion -Wno-shadow -Iinclude -fno-strict-aliasing -MMD -c $< -o $@
build/dos/font8x16.o: kernel/font8x16.c
	@mkdir -p $(@D)
	$(CC) --target=i686-elf -march=$(MARCH) $(CSTD) $(WARN) -Iinclude -ffreestanding -fno-pic -O2 -c $< -o $@
build/dos/RUNDOS.elf: $(DOS_OBJ) build/sdk/i386/crt0.o build/sdk/i386/libc.a build/sdk/i386/libgem.a apps/prg.ld
	$(call SDK_LINK,i386)
build/dos/RUNDOS.PRG: build/dos/RUNDOS.elf tools/elf2prg.py
	python3 tools/elf2prg.py $< $@
build/pc/kernel/dosblob.o: kernel/dosblob.S build/dos/RUNDOS.PRG
	@mkdir -p $(@D)
	$(CC) --target=i686-elf -DBLOBFILE='"build/dos/RUNDOS.PRG"' -c $< -o $@
-include $(wildcard build/dos/*.d)
.PHONY: test-dos
test-dos: pc apps
	tests/dos.sh
