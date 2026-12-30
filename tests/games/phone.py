"""What a phone does with the page of apps/games/signin.c. phone.py URL CODE"""
import html, socket, sys, urllib.error, urllib.parse, urllib.request
url, code = sys.argv[1:]; host = urllib.parse.urlsplit(url); bad = 0
def ok(what, v):
    global bad
    if not v: bad = 1; print("    not right:", what)
def get(u, d=None):
    try: r = urllib.request.urlopen(u, d, timeout=8); return r.status, r.read().decode()
    except urllib.error.HTTPError as e: return e.code, e.read().decode()
base = "%s://%s" % (host.scheme, host.netloc); silent = [socket.create_connection((host.hostname, host.port or 80), 8) for _ in range(3)]
ok("nothing without the secret", get(base + "/")[0] == 404 and get(base + "/AAAAAAAAAA")[0] == 404 and get(base + "/favicon.ico")[0] == 404)
ok("nor a prefix of it", get(url[:-1])[0] == 404 and get(url + "X")[0] == 404)
s, p = get(url); ok("the page", s == 200 and "auth.gog.com/auth?client_id=" in p and "<form method=post>" in p and "<ol>" in p)
l = urllib.parse.parse_qs(urllib.parse.urlsplit(html.unescape(p.split('href="')[1].split('"')[0])).query)
ok("the link to GOG", l == {"client_id": ["46899977096215655"], "redirect_uri": ["https://embed.gog.com/on_login_success?origin=client"], "response_type": ["code"], "layout": ["client2"]})
ok("a wrong address", "no code in that" in get(url, urllib.parse.urlencode({"a": "https://www.gog.com/<b>"}).encode())[1])
ok("too much", get(url, b"a=" + b"x" * 3900)[0] in (413, 431))
d = urllib.parse.urlencode({"a": "https://embed.gog.com/on_login_success?origin=client&code=" + code}).encode()
c = socket.create_connection((host.hostname, host.port or 80), 8)       # in three pieces
r = ("POST %s HTTP/1.1\r\nHost: x\r\nContent-Length: %d\r\n\r\n" % (host.path, len(d))).encode() + d
import time
for a in (r[:9], r[9:len(r) - 20], r[-20:]): c.sendall(a); time.sleep(.3)
a = b""
while (x := c.recv(4096)): a += x
ok("the code is taken", b"Your PC has it" in a); sys.exit(bad)
