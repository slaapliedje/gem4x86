"""A pretend home router on this PC (gate 127.0.0.1): router.py PROGRAM | serve LOG SECS. Its NAT-PMP and UPnP answers, good and bad."""
import http.server, re, socket, struct, subprocess, sys, threading, time
state = {}; log = []
def udp(port, f):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(('127.0.0.1', port))
    def run():
        while True:
            d, a = s.recvfrom(2000); r = f(d)
            if r: s.sendto(r, a)
    threading.Thread(target=run, daemon=True).start()
def pmp(d):
    if not state['pmp']: return None
    if d == b'\0\0': return struct.pack('>BBHI4s', 0, 128, state.get('pmperr', 0), 1, socket.inet_aton(state['ip']))
    v, op, _, i, e, life = struct.unpack('>BBHHHI', d); log.append(('pmp', op, i, e, life)); return struct.pack('>BBHIHHI', 0, 129, 0, 1, i, state.get('port', e or i), life)
def ssdp(d): return (b'HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nLocation: ' + state['loc'].encode() + b'\r\nST: x\r\n\r\n') if state['upnp'] and b'InternetGatewayDevice' in d else None
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def say(self, code, t): self.send_response(code); self.send_header('Content-Length', str(len(t))); self.end_headers(); self.wfile.write(t.encode())
    def do_GET(self): self.say(200, '<root><serviceList><service><serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType><controlURL>/no</controlURL></service></serviceList>' + 'x' * 5000 + '<service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><serviceId>a</serviceId><controlURL>' + state['ctl'] + '</controlURL></service></root>')
    def do_POST(self):
        b = self.rfile.read(int(self.headers['Content-Length'])).decode(); a = self.headers['SOAPAction'].strip('"').split('#')[1]; g = lambda k: (re.search(f'<{k}>(.*?)</{k}>', b) or [0, ''])[1]
        log.append((a, self.path, g('NewExternalPort'), g('NewInternalClient'), g('NewLeaseDuration'), g('NewProtocol')))
        if a == 'GetExternalIPAddress': return self.say(200, f"<r><NewExternalIPAddress>{state['ip']}</NewExternalIPAddress></r>")
        if a == 'AddPortMapping' and state.get('forever') and g('NewLeaseDuration') != '0': return self.say(500, '<errorCode>725</errorCode>')
        if a == 'AddPortMapping' and state.get('no'): return self.say(500, '<errorCode>718</errorCode>')
        self.say(200, '<ok/>')
web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H); threading.Thread(target=web.serve_forever, daemon=True).start(); W = web.server_port
udp(5351, pmp); udp(1900, ssdp); bad = []
if sys.argv[1] == 'serve':              # LOG SECS: only there, by NAT-PMP
    state.update(pmp=True, upnp=False, ip='203.0.113.7'); time.sleep(float(sys.argv[3])); open(sys.argv[2], 'w').write(''.join(f'{l[1:]}\n' for l in log)); sys.exit()
def case(name, want, out, logs, **s):
    state.clear(); state.update(dict(pmp=False, upnp=False, ip='203.0.113.7', loc=f'http://127.0.0.1:{W}/desc.xml', ctl='/ctl/ip'), **s); log.clear()
    r = subprocess.run([sys.argv[1], '30123'], capture_output=True, text=True, timeout=60).stdout.strip(); r2 = [l if l[0] == 'pmp' else l for l in log]
    if r != f'{want} {out}' or r2 != logs: bad.append(f'{name}: {r} {r2}')
A = lambda life: ('AddPortMapping', '/ctl/ip', '30123', '127.0.0.1', life, 'UDP'); G = ('GetExternalIPAddress', '/ctl/ip', '', '', '', ''); D = ('DeletePortMapping', '/ctl/ip', '30123', '', '', 'UDP')
P = [('pmp', 1, 30123, 30123, 7200), ('pmp', 1, 30123, 0, 0)]
case('NAT-PMP', 1, '203.0.113.7', P, pmp=True)
case('NAT-PMP before UPnP', 1, '203.0.113.7', P, pmp=True, upnp=True)
case('a provider in between', -2, '100.70.1.2', P, pmp=True, ip='100.70.1.2')
case('UPnP', 1, '203.0.113.7', [G, A('7200'), D], upnp=True)
case('UPnP, only for ever', 1, '203.0.113.7', [G, A('7200'), A('0'), D], upnp=True, forever=True)
case('UPnP, whole address', 1, '203.0.113.7', [G, A('7200'), D], upnp=True, ctl=f'http://127.0.0.1:{W}/ctl/ip')
case('UPnP refuses', -1, '203.0.113.7', [G, A('7200')], upnp=True, no=True)
case('NAT-PMP refuses, UPnP does it', 1, '203.0.113.7', [G, A('7200'), D], pmp=True, pmperr=2, upnp=True)
case('it points elsewhere', 0, '0.0.0.0', [], upnp=True, loc='http://192.0.2.1/x')
case('nobody', 0, '0.0.0.0', [])
print('FAIL' if bad else 'PASS', 'the router opens a port', '; '.join(bad)); sys.exit(bool(bad))
