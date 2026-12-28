# XGEM - notes for Claude sessions

Read this before changing the VDI. These rules came from real crashes found
with Fbench (the GEM benchmark) on the Falcon build under MultiTOS. An
earlier session overwrote src/vdi_text.c with an older copy and the crashes
came back - check any rewrite of these files against the rules below.

## Text output (src/vdi_text.c) - do not regress

- Every write in compose() must be bounds-checked against the buffer it is
  given, whatever the font header says (thicken, top, ul_size, widths) and
  however long the string. Never trust FONTHDR fields from GDOS fonts.
- string_width() works in `long` and saturates at 32767. A WORD sum wraps
  negative on long or bold strings, passes the size check, and then
  kmemset() gets a negative length - which wipes memory on the Atari and
  takes XGEM down (seen: kmemset(-61268), 17-row font, bold+light+skew).
- Long strings are drawn in chunks and tall fonts in horizontal bands
  (render()). Do not go back to "if it doesn't fit, draw it some other way".
- No large buffers on the stack. The VDI runs on the caller's MiNT kernel
  stack, which is small. Nested entries use the static nest_scratch with its
  own TAS lock; a doubly nested call skips the text rather than use the stack.
- The main scratch grows at font_register() (AES server context, so XGEM
  owns the block) to the tallest font + 2 rows for outline.
- Outline (TXT_OUTLINED, 0x10) is supported: vst_effects masks with 0x1F and
  vq_extnd reports 0x10. Keep both.

## VDI bindings

- v_justified (opcode 11, sub 10): the string length is contrl[3] - 2.
  gemlib does NOT zero-terminate intin (it reuses one static array), so never
  scan for a 0 - that picks up leftovers of earlier, longer strings.
  prim_gdp() takes nintin (contrl[3]) for this.
- In general take counts from contrl[], never from terminators in intin.

## Testing

- `make hostcheck` must pass for all three builds (STe, TT, Falcon).
- Fuzz the text code natively under AddressSanitizer after changing it:
  random fonts (including garbage header values), every effect combination
  (0..0x1F), justified text with non-zero leftovers in intin, clipping on
  and off, and nested calls (txt_lock held). The last clean run did 54,000
  draws with no errors.
- Fbench exercises all of this; its "Justified text" (test 28) and the GDOS
  effects tests are the ones that found these bugs.

## Blitter

- Programs read and switch XGEM's blitter use with AES opcode 184
  (XG_BLITTER); XBIOS 64 does not reach XGEM's VDI. Fbench relies on this,
  including on the Falcon. Keep XG_BLITTER's behaviour: intin[0] -1 = query,
  0 = off, 1 = on; returns the state, intout[1] = blitter present.

## Licence

- XGEM is GPL v2 or later (COPYING). Every new source file (.c .h .S .py,
  Makefile) starts with the same short header as the existing ones:
  "XGEM - Copyright (C) 2026 Francis C Bullen" + SPDX-License-Identifier:
  GPL-2.0-or-later. Don't copy in code under an incompatible licence.
