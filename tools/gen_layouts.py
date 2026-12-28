#!/usr/bin/env python3
"""gen_layouts.py > kernel/layouts.c -- PC keyboard layouts, from xkeyboard-config by way of libxkbcommon, in the Atari
ST's character set. Run by hand when a layout is added; the result is in the repository. -v: what can't be typed."""
import ctypes as C
import sys
import unicodedata as U

ST = {i: chr(i) for i in range(32, 127)}
ST.update(enumerate("ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥ßƒáíóúñÑªº¿⌐¬½¼¡«»ãõØøœŒÀÃÕ¨´†¶©®™ĳĲאבגדהוזחטיכלמנסעפצקרשתןךםףץ§∧∞αβΓπΣσµτΦΘΩδ∮ϕ∈∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²³¯", 0x80))
ST.update({0xEE: "€", 0xDE: "¤"})        # our fonts have them there (fontsigns.py)
CODE = {c: i for i, c in ST.items()}
CODE["μ"] = CODE["µ"]
# name shown, xkb layout, variant
LAYOUTS = [("USA", "us", ""), ("USA international", "us", "intl"), ("Dvorak", "us", "dvorak"), ("Colemak", "us", "colemak"),
           ("United Kingdom", "gb", ""), ("Ireland", "ie", ""), ("Germany, Austria", "de", ""), ("Switzerland, German", "ch", ""),
           ("Switzerland, French", "ch", "fr"), ("France", "fr", ""), ("Belgium", "be", ""), ("Canada, French", "ca", ""),
           ("Spain", "es", ""), ("Latin America", "latam", ""), ("Portugal", "pt", ""), ("Brazil", "br", ""), ("Italy", "it", ""),
           ("Netherlands", "nl", ""), ("Denmark", "dk", ""), ("Norway", "no", ""), ("Sweden", "se", ""), ("Finland", "fi", "")]
IDS = ["us", "intl", "dvorak", "colemak", "uk", "ie", "de", "ch", "chfr", "fr", "be", "ca", "es", "latam", "pt", "br", "it", "nl", "dk", "no", "se", "fi"]
# the keys of a layout: PC scan codes (set 1), 0x56 the one beside the left Shift, 0x73 Brazil's beside the right one
KEYS = [*range(0x02, 0x0E), *range(0x10, 0x1C), *range(0x1E, 0x2A), *range(0x2B, 0x36), 0x56, 0x73]
DEAD = {"grave": 1, "acute": 2, "circumflex": 3, "tilde": 4, "diaeresis": 5, "abovering": 6, "cedilla": 7}
MARK = {1: "̀", 2: "́", 3: "̂", 4: "̃", 5: "̈", 6: "̊", 7: "̧"}
ALONE = {1: "`", 2: "´", 3: "^", 4: "~", 5: "¨", 6: "°", 7: ","}

x = C.CDLL("libxkbcommon.so.0")
class Names(C.Structure):
    _fields_ = [(n, C.c_char_p) for n in ("rules", "model", "layout", "variant", "options")]
for f in ("xkb_context_new", "xkb_keymap_new_from_names"): getattr(x, f).restype = C.c_void_p
x.xkb_keymap_new_from_names.argtypes = [C.c_void_p, C.POINTER(Names), C.c_int]
x.xkb_keymap_key_get_syms_by_level.argtypes = [C.c_void_p, C.c_uint32, C.c_uint32, C.c_uint32, C.POINTER(C.POINTER(C.c_uint32))]
x.xkb_keymap_num_levels_for_key.argtypes = [C.c_void_p, C.c_uint32, C.c_uint32]
x.xkb_keymap_unref.argtypes = [C.c_void_p]
ctx = x.xkb_context_new(0)

def layout(lay, var):
    m = x.xkb_keymap_new_from_names(ctx, C.byref(Names(b"evdev", b"abnt2" if lay == "br" else b"pc105", lay.encode(), var.encode(), b"")), 0)
    out, lost = [], []
    for k in KEYS:
        row = []
        for level in range(4):
            p, v = C.POINTER(C.c_uint32)(), None
            if level < x.xkb_keymap_num_levels_for_key(m, (89 if k == 0x73 else 86 if k == 0x56 else k) + 8, 0) and \
               x.xkb_keymap_key_get_syms_by_level(m, (89 if k == 0x73 else 86 if k == 0x56 else k) + 8, 0, level, C.byref(p)) == 1:
                b = C.create_string_buffer(64); x.xkb_keysym_get_name(p[0], b, 64); n = b.value.decode()
                u = chr(x.xkb_keysym_to_utf32(p[0]))
                if n.startswith("dead_"): v = DEAD.get(n[5:])
                elif u in CODE: v = u
                if v is None and u != "\0": lost.append((level, u))
                elif v is None and n != "NoSymbol": lost.append((level, n))
            row.append(v)
        out.append(row)
    x.xkb_keymap_unref(m)
    return out, lost

def byte(v): return 0 if v is None else v if isinstance(v, int) else CODE[v]
def lit(v): return str(v) if v < 32 else "'\\%s'" % chr(v) if v in (39, 92) else "'%s'" % chr(v) if v < 127 else "0x%02x" % v

w = sys.stdout.write
w("""/* PC keyboard layouts: made by tools/gen_layouts.py, not by hand. From xkeyboard-config (X.Org, free: the licences are in
 * docs/xkeyboard-config.txt), in the ST's character set. A layout is four characters for each of its keys: plain, with
 * Shift, with AltGr, with both. 1 to 7 are dead keys: they wait for a letter (kbd_dead), 0 is nothing. */
#include <tos/keytbl.h>

""")
w("const UBYTE kbd_keys[NKEYS] = { %s };      /* Atari scan codes */\n" % ", ".join("0x%02x" % (0x60 if k == 0x56 else k) for k in KEYS))
w("const UBYTE kbd_alone[8] = { 0, %s };\n" % ", ".join(lit(CODE[ALONE[i]]) for i in range(1, 8)))
comp = []
for a, mk in MARK.items():
    for i, ch in sorted(ST.items()):
        d = U.normalize("NFD", ch)
        if len(d) == 2 and d[1] == mk and d[0] in CODE: comp.append((a, CODE[d[0]], i))
w("/* accent, letter, both */\nconst UBYTE kbd_dead[][3] = {\n")
for i in range(0, len(comp), 8): w("\t" + " ".join("{ %d, %s, 0x%02x }," % (a, lit(b), c) for a, b, c in comp[i:i + 8]) + "\n")
w("\t{ 0 }\n};\n\nconst struct layout kbd_layouts[] = {\n")
for (name, lay, var), ident in zip(LAYOUTS, IDS):
    t, lost = layout(lay, var)
    if "-v" in sys.argv: sys.stderr.write("%-20s %s\n" % (name, " ".join("%s%s" % ("" if l < 2 else "+", c) for l, c in lost if l < 2 or c == "€")))
    caps = [i for i, r in enumerate(t) if isinstance(r[0], str) and isinstance(r[1], str) and r[0] != r[1] and r[0].upper() == r[1]]
    bits = [sum(1 << (i & 7) for i in caps if i >> 3 == b) for b in range(7)]
    w('\t{ "%s", "%s", { %s }, {\n' % (ident, name, ", ".join("0x%02x" % b for b in bits)))
    for i in range(0, len(t), 6): w("\t\t" + " ".join("{ %s }," % ", ".join(lit(byte(v)) for v in r) for r in t[i:i + 6]) + "\n")
    w("\t} },\n")
w("};\nconst int kbd_nlayouts = sizeof kbd_layouts / sizeof *kbd_layouts;\n")
