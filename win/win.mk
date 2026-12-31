# The Windows runner (win/runwin.c), carried by the i386 PC kernel (kernel/winblob.S)
WIN_OBJ := $(addprefix build/win/,runwin.o kernel32.o user32.o controls.o gdi32.o fonts.o advapi32.o shlink.o version.o driver.o threads.o wave.o dx.o film.o music.o dlls.o)
build/win/%.o: win/%.c $(MINTLIB_GEN)
	@mkdir -p $(@D)
	$(CC) $(call SDK_CFLAGS,i386) $(WARN) -Wno-sign-conversion -Wno-shadow -Wno-int-to-pointer-cast -Wno-format-nonliteral -Iinclude -fno-strict-aliasing -fno-omit-frame-pointer -MMD -c $< -o $@
build/win/RUNWIN.elf: $(WIN_OBJ) build/sdk/i386/crt0.o build/sdk/i386/libc.a build/sdk/i386/libgem.a apps/prg.ld
	$(call SDK_LINK,i386)
build/win/RUNWIN.PRG: build/win/RUNWIN.elf tools/elf2prg.py
	python3 tools/elf2prg.py $< $@
build/pc/kernel/winblob.o: kernel/winblob.S build/win/RUNWIN.PRG
	@mkdir -p $(@D)
	$(CC) --target=i686-elf -DBLOBFILE='"build/win/RUNWIN.PRG"' -c $< -o $@
-include $(wildcard build/win/*.d)
