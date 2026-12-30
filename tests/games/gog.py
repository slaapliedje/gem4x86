"""A server that plays GOG for GAMES.APP built with -DTEST: gog.py PORT LOG. The path begins with the name of GOG's server."""
import hashlib, http.server, json, random, sys, urllib.parse as u, zlib
log = open(sys.argv[2], "w", buffering=1); key = ["none", 0]
D = {"11": ("Alpha™", 1985, True, None), "12": ("Béta", 1998, False, ["DirectX", "nGlide"]), "13": ("Gamma", 2017, False, []), "14": ("Delta", 1997, False, ["MSVC2019"])}
# the files of Alpha: a DOS program that writes its parameters to PLAYED.TXT, a large file in three pieces, and what must not come
com = bytes.fromhex("b43c31c9ba2b01cd2189c3b440b5008a0e8000ba8100cd21b43ecd21b8004ccd21").ljust(0x2B, b"\x90") + b"PLAYED.TXT\0"
big = random.Random(5).randbytes(700000); store = {}
def cut(b, n=300000):
    r = []
    for i in range(0, len(b), n):
        z = zlib.compress(b[i:i + n]); m = hashlib.md5(z).hexdigest(); store[m] = z
        r.append({"md5": hashlib.md5(b[i:i + n]).hexdigest(), "size": len(b[i:i + n]), "compressedMd5": m, "compressedSize": len(z)})
    return r
F = {"GAME.COM": com, "Data\\Big File.bin": big, "app\\dosboxA.conf": b"[autoexec]\r\n@echo off\r\nmount c ..\r\nc:\r\ncls\r\ngame.com -x 7\r\nexit\r\n", "EMPTY.DAT": b"",
     "goggame-11.info": b'{"playTasks":[{"isPrimary":true,"arguments":"-conf \\"..\\\\dosboxA.conf\\" -c exit"}]}', "unins000.exe": b"no", "..\\..\\EVIL.TXT": b"no", "DOSBOX\\dosbox.exe": b"no"}
depot = {"depot": {"items": [{"type": "DepotFile", "path": p, "chunks": cut(b)} for p, b in F.items()]}}
spoil = [depot["depot"]["items"][1]["chunks"][1]["compressedMd5"]]; names = {c["compressedMd5"]: "%s:%d" % (i["path"], n) for i in depot["depot"]["items"] for n, c in enumerate(i["chunks"])}
if len(sys.argv) > 3: key[:] = ["K1-secret", 1]
OLD = [("/GAME.COM", com), ("/DATA/BIG.BIN", big * 8), ("13/app/dosboxB_single.conf", b"[autoexec]\nmount c ..\nc:\ngame -y\n"), ("/ZERO", b""), ("/unins000.dat", b"no")]
MAIN = b"junk"; o = []
for p, b in OLD: o.append((p, len(MAIN), b)); MAIN += b
OLD = o
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"; spoiled = 0
    def log_message(self, *a): pass
    def out(self, d, s=200):
        b = d if isinstance(d, bytes) else json.dumps(d).encode()
        self.send_response(s); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        p = u.urlsplit(self.path); q = dict(u.parse_qsl(p.query)); w = p.path
        tok = self.headers.get("Authorization", "") == "Bearer T%d" % key[1]
        if w == "/auth.gog.com/token":
            good = q.get("grant_type") == "authorization_code" and q.get("code") == "TESTcode_0123456789-abcdefghij" and q.get("redirect_uri") == "https://embed.gog.com/on_login_success?origin=client" \
                or q.get("grant_type") == "refresh_token" and q.get("refresh_token") == key[0]
            print("token", q.get("grant_type"), good, file=log)
            if not good: return self.out({"error": "invalid_grant"}, 400)
            key[1] += 1; key[0] = "K%d-secret" % key[1]
            return self.out({"expires_in": 3600, "access_token": "T%d" % key[1], "refresh_token": key[0], "user_id": "1"})
        if w == "/embed.gog.com/account/getFilteredProducts":
            print("page", q.get("page"), tok, file=log)
            if not tok: return self.out({}, 401)
            ids = [["11", "12"], ["13", "14"]][int(q["page"]) - 1]
            return self.out({"totalPages": 2, "products": [{"tags": [], "id": int(i), "title": D[i][0]} for i in ids]})
        if w == "/content-system.gog.com/products/13/secure_link":
            good = tok and q.get("type") == "depot" and q.get("path") == "/windows/4711/"; print("old link", good, file=log)
            return self.out({"urls": [{"url_format": "{base_url}/{token}{path}", "parameters": {"base_url": "https://files.gog.com", "token": "T~2", "path": "/v1/13/4711/"}}]} if good else {}, 200 if good else 403)
        if w == "/content-system.gog.com/products/11/secure_link":
            print("link", tok, file=log)
            return self.out({"urls": [{"endpoint_name": "x", "url_format": "{base_url}/t={token}{path}?a=1", "parameters": {"base_url": "https://files.gog.com", "token": "T~1", "path": "/store/11"}}]} if tok else {}, 200 if tok else 401)
        if w.startswith("/files.gog.com/t=T~1/store/11/") and p.query == "a=1":
            m = w.split("/")[-1]; b = store.get(m, b""); good = w.endswith("/%s/%s/%s" % (m[:2], m[2:4], m)); print("piece", names.get(m), good, file=log)
            if m in spoil: spoil.remove(m); b = b[:5000] + b"\0\1\2" + b[5003:]
            return self.out(b)
        if w == "/cdn.gog.com/m/11": return self.out(zlib.compress(json.dumps({"buildId": "77", "depots": [{"productId": "11", "languages": ["en-US"], "manifest": "ab" * 16}, {"productId": "11", "languages": ["de-DE"], "manifest": "cd" * 16}]}).encode()))
        if w == "/cdn.gog.com/content-system/v2/meta/ab/ab/" + "ab" * 16: return self.out(zlib.compress(json.dumps(depot).encode()))
        i = w.rstrip("/").split("/"); print("about", w, "Authorization" in self.headers, file=log)
        if w.startswith("/api.gog.com/v2/games/"):
            return self.out({"isUsingDosBox": D[i[-1]][2], "size": 7, "_embedded": {"product": {"id": int(i[-1]), "globalReleaseDate": "%d-01-01T00:00:00+01:00" % D[i[-1]][1]}}})
        if w.startswith("/content-system.gog.com/products/"): return self.out({"items": [{"generation": 1 if i[3] == "13" else 2, "build_id": "77", "link": "https://cdn.gog.com/m/" + i[3]}]})
        if w == "/cdn.gog.com/m/13": return self.out(b'\n{ "product": {"timestamp": 4711, "depots": [{"redist": "DOSBox"}, {"languages": ["English"], "gameIDs": ["13"], "manifest": "old.json"}, {"languages": ["German"], "gameIDs": ["13"], "manifest": "no.json"}]}}')     # the older kind
        if w == "/cdn.gog.com/m/old.json": return self.out({"version": 1, "depot": {"files": [{"path": p, "offset": o, "size": len(b), "hash": hashlib.md5(b).hexdigest(), "url": "13/main.bin"} for p, o, b in OLD]}})
        if w == "/files.gog.com/T~2/v1/13/4711/main.bin":
            a, z = map(int, self.headers["Range"].split("=")[1].split("-")); b = MAIN[a:z + 1]; print("part", a, z, file=log)
            if a == OLD[1][1] and not H.spoiled: H.spoiled = 1; b = b[:-1] + bytes([b[-1] ^ 1])
            return self.out(b, 206)
        if w.startswith("/cdn.gog.com/m/"): return self.out(zlib.compress(json.dumps({"dependencies": D[i[-1]][3], "x": "\0"}).encode()))
        self.out({}, 404)
http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
