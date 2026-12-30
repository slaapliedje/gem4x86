#!/usr/bin/env python3
"""Tries games by itself: run.py OUT DIR ID... Each of DIR/ID/ (tests/games/fetch.c) is started in an emulated PC of its own, keys are
pressed, pictures taken and the sound recorded. OUT/ID.json has what came of it, OUT/ID.png the pictures. JOBS=n at once.
What a machine can tell: "crash", "no start", "ended", "black", "text", "still" (a picture, but nothing moves or answers) or "runs"."""
import concurrent.futures as cf, hashlib, json, os, shutil, socket, struct, subprocess, sys, time
from PIL import Image, ImageChops
out, src, ids = sys.argv[1], sys.argv[2], sys.argv[3:]
env = dict(os.environ, MTOOLS_SKIP_CHECK="1", PLAIN="1"); XG = os.environ.get("XGEM", os.path.expanduser("~/dev/xgem-x86")) + "/dist/PC/XGEM"
KERNEL = os.environ.get("KERNEL", "build/pc/tos.elf"); W, H = 800, 600
def sh(*a): subprocess.run(a, env=env, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
def system(img):
    sh("tests/mkdisk.sh", img, "build/none"); fs = img + "@@1048576"; cnf = img + ".cnf"
    open(cnf, "wb").write(b"shell=C:\\XGEM\\XDESK.APP\r\ndesktops=all\r\nworkspace=8192,,,Main,tos4\r\nrun=1,C:\\PLAY.APP\r\n")
    sh("mmd", "-i", fs, "::XGEM"); sh("mcopy", "-i", fs, *[f"{XG}/{f}" for f in os.listdir(XG) if f[-4:] in (".PRG", ".APP")], "::XGEM"); sh("mcopy", "-i", fs, cnf, "::XGEM/XGEM.CNF"); sh("mcopy", "-i", fs, os.environ.get("PLAY", "build/games/PLAY.APP"), "::PLAY.APP"); os.unlink(cnf)
def disk(img, d):                       # FAT32 or 16, half as large again as the game
    mb = max(40, sum(os.path.getsize(os.path.join(p, f)) + 32768 for p, _, fs in os.walk(d) for f in fs) * 3 // 2 // 2**20 + 24); n = mb * 2048       # (clusters are up to 32 KB)
    with open(img, "wb") as f: f.truncate(2048 * 512 + n * 512)
    big = mb > 520; subprocess.run(["sfdisk", "-q", img], input=b"label: dos\n2048,%d,%s\n" % (n, b"0c" if big else b"06"), check=True, stdout=subprocess.DEVNULL)
    sh("mkfs.fat", "-F", "32" if big else "16", "--offset=2048", img, str(mb * 1024)); fs = img + "@@1048576"
    sh("mmd", "-i", fs, "::G"); sh("mcopy", "-s", "-Q", "-i", fs, *[os.path.join(d, f) for f in os.listdir(d) if not f.lower().endswith(".pdf")], "::G")
    for p, _, fs in os.walk(d):         # without the "exit" at the end: so what it said last can be read
        for f in fs:
            if f.lower().endswith(".conf"):
                t = open(os.path.join(p, f), "rb").read(); n = b"\n".join(l for l in t.split(b"\n") if l.strip().lower() not in (b"exit", b"@exit"))
                if n != t: open(img + ".c", "wb").write(n); sh("mcopy", "-o", "-i", img + "@@1048576", img + ".c", "::G/" + os.path.relpath(os.path.join(p, f), d)); os.unlink(img + ".c")
KEYS = [("", 16), ("", 5), ("spc", 5), ("ret", 5), ("1", 4), ("ret", 5), ("s", 4), ("ret", 5), ("click", 4), ("spc", 6), ("right", 4), ("ret", 5), ("click", 6)]        # (no Esc: many end then)
if os.environ.get("KEYS"): KEYS = [(k.split(":")[0], int(k.split(":")[1])) for k in os.environ["KEYS"].split()]        # "esc:4 6:3 ret:9": other keys, and how long to wait after each
def one(i):
    try: return try_(i)
    except Exception as e: return {"id": i, "result": "trouble", "log": ["PLAY: " + repr(e)[:80]]}
def try_(i):
    t = f"{out}/{i}"; r = {"id": i, "kernel": hashlib.md5(open(KERNEL, "rb").read()).hexdigest()[:8]}
    for x in os.listdir(out):
        if x.startswith(i + "."): os.unlink(f"{out}/{x}")
    system(t + ".sys"); disk(t + ".dsk", f"{src}/{i}"); open(t + ".log", "w").close()
    q = subprocess.Popen(["qemu-system-i386", "-M", "pc,accel=kvm", "-kernel", KERNEL, "-append", f"gem tee mint xgem fb={W}x{H}x16", "-m", "128", "-rtc", "base=localtime",
        "-drive", f"file={t}.sys,format=raw,if=ide,index=0", "-drive", f"file={t}.dsk,format=raw,if=ide,index=1", "-audiodev", f"wav,id=snd,path={t}.wav", "-device", "intel-hda", "-device", "hda-output,audiodev=snd",
        "-vga", "std,retrace=precise", "-display", "none", "-no-reboot", "-debugcon", f"file:{t}.log", "-monitor", f"unix:{t}.sock,server,nowait"], stderr=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    pics = []
    try:
        for _ in range(100):
            if os.path.exists(t + ".sock"): break
            time.sleep(.1)
        s = socket.socket(socket.AF_UNIX); s.connect(t + ".sock"); s.settimeout(15)
        def mon(c):
            s.sendall(c.encode() + b"\n"); b = b""
            while b.count(b"(qemu)") < 1 or not b.rstrip().endswith(b"(qemu)"):
                x = s.recv(4096)
                if not x: break
                b += x
        mon("")
        for _ in range(60):             # until the game was started
            time.sleep(1)
            if "PLAY: started" in open(t + ".log", errors="replace").read() or "PLAY: no start" in open(t + ".log", errors="replace").read(): break
        for n, (key, wait) in enumerate(KEYS):
            if key == "click": mon("mouse_button 1"); time.sleep(.15); mon("mouse_button 0")
            elif key.startswith("move"): mon("mouse_move " + key[4:].replace(",", " "))
            elif key: mon("sendkey " + key)
            time.sleep(wait - 1); a = f"{t}.{n}a.ppm"; b = f"{t}.{n}b.ppm"; mon("screendump " + a); time.sleep(1); mon("screendump " + b); time.sleep(.2)
            pics.append((Image.open(a).convert("RGB").copy(), Image.open(b).convert("RGB").copy())); os.unlink(a); os.unlink(b)
        mon("quit")
    except Exception as e: r["trouble"] = repr(e)[:200]
    finally:
        try: q.wait(8)
        except subprocess.TimeoutExpired: q.kill()
    log = open(t + ".log", errors="replace").read().replace("\r", ""); tail = log[log.find("PLAY:"):] if "PLAY:" in log else log[-600:]
    r["log"] = [l[:200] for l in tail.split("\n") if l.strip()][:40]
    def ink(p): c = p.resize((160, 120)).getcolors(20000); return max(n for n, _ in c) / 19200, len(c)
    def letters(p):                     # the VGA's text mode: no more than two colours in the place of any letter
        w, h = p.size; cw = {720: 9, 640: 8, 360: 9, 320: 8}.get(w)
        if not cw or h != 400: return False
        return all(len(p.crop((x, y, x + cw, y + 16)).getcolors()) <= 2 for y in range(0, h, 16) for x in range(0, w, cw))
    def alike(a, b): return a.size == b.size and ImageChops.difference(a, b).getbbox() is None
    game = [(a, b) for a, b in pics if a.size != (W, H)]
    r["sizes"] = sorted({"%dx%d" % a.size for a, _ in pics}); r["moves"] = sum(not alike(a, b) for a, b in game)
    r["answers"] = sum(not alike(x[1], y[0]) for x, y in zip(game, game[1:])); graphics = [a for a, _ in game if not letters(a)]
    try:
        w = open(t + ".wav", "rb").read()[44:]; k = struct.unpack("<%dh" % (len(w) // 2), w[:len(w) // 2 * 2]); r["sound"] = round(sum(max(map(abs, k[j:j + 4410])) > 300 for j in range(0, len(k), 4410)) / max(1, len(k) / 4410), 2)
    except Exception: r["sound"] = None
    bad = any(x in tail for x in ("PANIC", "xception", "invalid opcode", "page fault", "not implemented")); ends = bool(pics) and pics[-1][0].size == (W, H)
    r["result"] = "trouble" if "trouble" in r or not pics else "no start" if "PLAY: no start" in log else "crash" if bad else "ended" if ends else "black" if all(ink(a)[0] > .995 for a, _ in game) else "text" if not graphics else \
        "runs" if r["moves"] + r["answers"] >= 2 else "still"
    if pics:
        o = Image.new("RGB", (5 * 325, 3 * 245))
        for n, (a, _) in enumerate(pics): o.paste(a.resize((320, 240)), (n % 5 * 325, n // 5 * 245))
        o.save(t + ".png")
    json.dump(r, open(t + ".json", "w"), indent=1)
    for x in (".sys", ".dsk", ".sock", ".wav"):
        if os.path.exists(t + x): os.unlink(t + x)
    return r
os.makedirs(out, exist_ok=True); os.makedirs("build/none", exist_ok=True)
with cf.ThreadPoolExecutor(int(os.environ.get("JOBS", "6"))) as ex:
    for r in ex.map(one, ids): print(r["id"], r["result"], "moves", r.get("moves"), "answers", r.get("answers"), "sound", r.get("sound"), *r.get("sizes", []), "|", next((l for l in r.get("log", []) if "PLAY:" in l), "")[:90], flush=True)
