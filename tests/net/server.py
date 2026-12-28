#!/usr/bin/env python3
"""The other side of NETTEST.TOS: server.py PORT; on 127.0.0.1 only."""
import socket, socketserver, sys, threading, time
PORT = int(sys.argv[1])
block = bytes((i * 7 + (i >> 8) * 13 + (i >> 16)) & 255 for i in range(8000000))

class Tcp(socketserver.StreamRequestHandler):
    def handle(self):
        for line in self.rfile:
            w = line.split()
            if w[0] == b'echo':
                self.wfile.write(w[1] + b'\n')
            elif w[0] == b'later':
                time.sleep(1)
                self.wfile.write(b'late\n')
            elif w[0] == b'send':
                self.wfile.write(block[:int(w[1])])
                return
            elif w[0] == b'take':
                n = int(w[1])
                self.wfile.write(b'good\n' if self.rfile.read(n) == block[:n] else b'bad\n')

class Udp(socketserver.BaseRequestHandler):
    def handle(self):
        d, s = self.request
        s.sendto(d.upper() + b'!', self.client_address)

class Dns(socketserver.BaseRequestHandler):            # localhost.tosx86.test is 10.1.2.3
    def handle(self):
        d, s = self.request
        q = d[12:]
        q = q[:q.index(b'\0') + 5]
        ok = b'localhost' in q and q[-4:-2] == b'\0\1'
        s.sendto(d[:2] + (b'\x81\x80' if ok else b'\x81\x83') + b'\0\1' + (b'\0\1' if ok else b'\0\0') + b'\0\0\0\0' + q +
                 (b'\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4\x0a\1\2\3' if ok else b''), self.client_address)

socketserver.ThreadingTCPServer.allow_reuse_address = True
socketserver.ThreadingTCPServer.daemon_threads = True
held = socket.socket()
held.bind(('127.0.0.1', PORT + 1))         # taken, but nobody listens: refused, whatever else runs here
threading.Thread(target=socketserver.UDPServer(('127.0.0.1', PORT), Udp).serve_forever, daemon=True).start()
threading.Thread(target=socketserver.UDPServer(('127.0.0.1', PORT + 2), Dns).serve_forever, daemon=True).start()
socketserver.ThreadingTCPServer(('127.0.0.1', PORT), Tcp).serve_forever()
