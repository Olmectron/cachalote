#!/usr/bin/env python3
"""places.py FOLDER [PORT]: serves a folder, read only, by every protocol of src/places, to try them against: nxn PORT, http PORT+1 (as a web server that knows
WebDAV; below /plain/, one that doesn't), ftp PORT+2, smb PORT+3 (share "games", name "ana", password "secreto"), nfs PORT+4 (export /games; the port mapper on 111,
which only root can have). For tests only: what they do wrong, and what they do right by chance, they do alike for everybody."""
import hashlib, hmac, os, re, socket, socketserver, struct, sys, threading, urllib.parse

ROOT = os.path.abspath(sys.argv[1])
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 28380


def local(p):
    p = os.path.normpath(ROOT + '/' + p.lstrip('/'))
    return p if p == ROOT or p.startswith(ROOT + os.sep) else ROOT + '/nowhere'


def inside(p):
    return sorted(os.scandir(p), key=lambda e: e.name.lower())


class Stream(socketserver.BaseRequestHandler):
    def setup(self):
        self.request.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    def exactly(self, n):
        b = bytearray()
        while len(b) < n:
            k = self.request.recv(n - len(b))
            if not k:
                raise ConnectionError
            b += k
        return bytes(b)

    def handle(self):
        try:
            self.serve()
        except (ConnectionError, BrokenPipeError):
            pass


class Nxn(Stream):
    def serve(self):
        f = None
        while True:
            magic, op, at, n, _ = struct.unpack('<4sIQII', self.exactly(24))
            assert magic == b'NXN1'
            say = lambda how, size, data=b'': self.request.sendall(struct.pack('<4sIQ', b'NXN1', how, size) + data)
            if op == 2:
                f.seek(at)
                d = f.read(n)
                say(0, len(d), d)
                continue
            p = local(self.exactly(n).decode())
            if op == 1:
                if os.path.isfile(p):
                    f = open(p, 'rb')
                    say(0, os.path.getsize(p))
                else:
                    say(2, 0)
            elif op == 3:
                if os.path.isdir(p):
                    d = ''.join('D %s\n' % e.name if e.is_dir() else 'F %d %s\n' % (e.stat().st_size, e.name) for e in inside(p)).encode()
                    say(0, len(d), d)
                else:
                    say(2, 0)


class Http(Stream):
    def serve(self):
        f = self.request.makefile('rb')
        while True:
            l = f.readline()
            if not l:
                return
            how, path, _ = l.decode().split()
            h = {}
            while (l := f.readline().strip()):
                k, v = l.decode().split(':', 1)
                h[k.lower()] = v.strip()
            f.read(int(h.get('content-length', 0)))
            path = urllib.parse.unquote(path)
            plain = path.startswith('/plain/')
            p = local(path[6:] if plain else path)

            def say(code, body=b'', more='', kind='text/html'):
                self.request.sendall(('HTTP/1.1 %d X\r\nContent-Length: %d\r\nContent-Type: %s\r\n%s\r\n' % (code, len(body), kind, more)).encode() + (body if how != 'HEAD' else b''))
            if how == 'PROPFIND' and plain:
                say(405)
            elif not os.path.exists(p):
                say(404, b'no')
            elif how == 'PROPFIND':
                x = '<?xml version="1.0"?><D:multistatus xmlns:D="DAV:">'
                for name, q in [('', p)] + [(e.name, e.path) for e in inside(p)]:
                    href = urllib.parse.quote(path.rstrip('/') + '/' + name + ('/' if name and os.path.isdir(q) else ''))
                    x += '<D:response><D:href>%s</D:href><D:propstat><D:prop>' % href.replace('&', '&amp;')
                    x += '<D:resourcetype><D:collection/></D:resourcetype>' if os.path.isdir(q) else '<D:resourcetype/><D:getcontentlength>%d</D:getcontentlength>' % os.path.getsize(q)
                    x += '</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>'
                b = (x + '</D:multistatus>').encode()
                self.request.sendall(b'HTTP/1.1 207 Multi\r\nTransfer-Encoding: chunked\r\n\r\n' + b''.join(b'%x\r\n%s\r\n' % (len(b[k:k + 700]), b[k:k + 700]) for k in range(0, len(b), 700)) + b'0\r\n\r\n')
            elif os.path.isdir(p):
                say(200, ('<a href="../">..</a><a href="?C=N;O=D">Name</a>' + ''.join('<a href="%s">%s</a>\n' % (urllib.parse.quote(e.name) + ('/' if e.is_dir() else ''), e.name) for e in inside(p))).encode())
            else:
                size = os.path.getsize(p)
                r = re.match(r'bytes=(\d+)-(\d*)', h.get('range', ''))
                with open(p, 'rb') as g:
                    a, b = (int(r[1]), min(int(r[2] or size - 1), size - 1)) if r else (0, size - 1)
                    g.seek(a)
                    say(206 if r else 200, g.read(b - a + 1), 'Content-Range: bytes %d-%d/%d\r\n' % (a, b, size) if r else '', 'application/octet-stream')


class Ftp(Stream):
    def serve(self):
        f, say = self.request.makefile('rb'), lambda s: self.request.sendall((s + '\r\n').encode())
        say('220-hello\r\n220 there')
        rest, ear, cwd = 0, None, '/'
        while (l := f.readline()):
            q, _, a = l.decode().strip().partition(' ')
            q = q.upper()
            if q == 'USER': say('331 password')
            elif q == 'PASS': say('230 in')
            elif q == 'TYPE': say('200 fine')
            elif q == 'EPSV':
                ear = socket.create_server((self.request.getsockname()[0], 0))
                say('229 Entering (|||%d|)' % ear.getsockname()[1])
            elif q == 'SIZE': say('213 %d' % os.path.getsize(local(a)) if os.path.isfile(local(a)) else '550 no')
            elif q == 'REST': rest = int(a); say('350 from there')
            elif q == 'MLSD' and os.path.isdir(local(a)):
                say('150 here')
                c, _ = ear.accept()
                c.sendall(b'type=cdir;size=0; .\r\n' + ''.join('type=%s;size=%d;modify=20260101000000; %s\r\n' % ('dir' if e.is_dir() else 'file', e.stat().st_size, e.name) for e in inside(local(a))).encode())
                c.close()
                say('226 done')
            elif q == 'RETR' and os.path.isfile(local(a)):
                say('150 here')
                c, _ = ear.accept()
                try:
                    with open(local(a), 'rb') as g:
                        g.seek(rest)
                        while (d := g.read(1 << 17)):
                            c.sendall(d)
                    r = '226 done'
                except OSError:
                    r = '426 cut'
                c.close()
                say(r)
                rest = 0
            else: say('550 no' if q in ('MLSD', 'RETR') else '500 what')


def text(b):
    return struct.pack('>I', len(b)) + b + bytes(-len(b) % 4)


class Nfs(Stream):
    """The three programs in one: port mapper, mount, NFS 3. A handle is the path."""
    def serve(self):
        while True:
            q = b''
            while True:
                h, = struct.unpack('>I', self.exactly(4))
                q += self.exactly(h & 0x7FFFFFFF)
                if h >> 31:
                    break
            i, _, _, prog, vers, what = struct.unpack('>6I', q[:24])
            at = 24
            for _ in range(2):
                n, = struct.unpack('>I', q[at + 4:at + 8])
                at += 8 + (n + 3 & ~3)
            r = self.answer(prog, what, q[at:])
            r = struct.pack('>6I', i, 1, 0, 0, 0, 0) + r
            # (in two parts, as some do)
            k = min(len(r) // 2 & ~3, 300)
            self.request.sendall(struct.pack('>I', k) + r[:k] + struct.pack('>I', 0x80000000 | len(r) - k) + r[k:])

    @staticmethod
    def about(p):
        d = os.path.isdir(p)
        return struct.pack('>5IQQ2IQQ6I', 2 if d else 1, 0o755, 1, 0, 0, os.path.getsize(p), os.path.getsize(p), 0, 0, 1, abs(hash(p)) >> 1, 0, 0, 0, 0, 0, 0)

    def answer(self, prog, what, a):
        def one(a):
            n, = struct.unpack('>I', a[:4])
            return a[4:4 + n], a[4 + (n + 3 & ~3):]
        if prog == 100000:
            return struct.pack('>I', PORT + 4)
        if prog == 100005:
            if what == 5:
                return struct.pack('>I', 1) + text(b'/games') + struct.pack('>II', 0, 0)
            p, _ = one(a)
            return struct.pack('>I', 0) + text(b'/') + struct.pack('>II', 1, 1) if p == b'/games' else struct.pack('>I', 13)
        h, a = one(a)
        p = h.decode()
        if what == 19:
            return struct.pack('>I', 0) + struct.pack('>I', 1) + self.about(local(p)) + struct.pack('>7IQQQI', 1 << 19, 1 << 19, 4096, 1 << 19, 1 << 19, 4096, 32768, 1 << 60, 1, 0, 27)
        if what == 1:
            return struct.pack('>I', 0) + self.about(local(p))
        if what == 3:
            n, _ = one(a)
            q = (p.rstrip('/') + '/' + n.decode())
            if not os.path.exists(local(q)):
                return struct.pack('>III', 2, 1, 0)
            return struct.pack('>I', 0) + text(q.encode()) + struct.pack('>I', 1) + self.about(local(q)) + struct.pack('>I', 0)
        if what == 6:
            at, n = struct.unpack('>QI', a[:12])
            with open(local(p), 'rb') as f:
                f.seek(at)
                d = f.read(min(n, 1 << 19))
            return struct.pack('>II', 0, 1) + self.about(local(p)) + struct.pack('>II', len(d), 0) + text(d)
        if what == 17:
            at, = struct.unpack('>Q', a[:8])
            v = inside(local(p))[at:at + 7]
            r = struct.pack('>II', 0, 1) + self.about(local(p)) + bytes(8)
            for k, e in enumerate(v):
                r += struct.pack('>IQ', 1, k + 1) + text(e.name.encode()) + struct.pack('>QI', at + k + 1, 1) + self.about(e.path) + struct.pack('>I', 1) + text(b'/x')
            return r + struct.pack('>II', 0, len(v) < 7)
        return struct.pack('>I', 10004)


def md4(m):
    F, G, H = lambda x, y, z: x & y | ~x & z, lambda x, y, z: x & y | x & z | y & z, lambda x, y, z: x ^ y ^ z
    rot = lambda v, s: (v << s | (v & 0xFFFFFFFF) >> 32 - s) & 0xFFFFFFFF
    n = len(m)
    m += b'\x80' + bytes((55 - n) % 64) + struct.pack('<Q', 8 * n)
    s = [0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476]
    for o in range(0, len(m), 64):
        x = struct.unpack('<16I', m[o:o + 64])
        a, b, c, d = s
        for f, k, order, by in ((F, 0, range(16), (3, 7, 11, 19)), (G, 0x5A827999, [i + 4 * j for i in range(4) for j in range(4)], (3, 5, 9, 13)), (H, 0x6ED9EBA1, (0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15), (3, 9, 11, 15))):
            for i, j in enumerate(order):
                a = rot(a + (f(b, c, d) & 0xFFFFFFFF) + x[j] + k & 0xFFFFFFFF, by[i % 4])
                a, b, c, d = d, a, b, c
        s = [u + v & 0xFFFFFFFF for u, v in zip(s, (a, b, c, d))]
    return struct.pack('<4I', *s)


class Smb(Stream):
    def serve(self):
        self.key, names, handles, last = None, {}, {}, 0
        while True:
            n, = struct.unpack('>I', self.exactly(4))
            q = self.exactly(n)
            assert q[:4] == b'\xfeSMB' and struct.unpack('<H', q[4:6])[0] == 64
            charge, = struct.unpack('<H', q[6:8])
            cmd, = struct.unpack('<H', q[12:14])
            flags, = struct.unpack('<I', q[16:20])
            mid, = struct.unpack('<Q', q[24:32])
            assert mid == last, (mid, last)
            last += max(charge, 1)
            b = q[64:]
            if self.key:
                assert flags & 8 and hmac.new(self.key, q[:48] + bytes(16) + b, hashlib.sha256).digest()[:16] == q[48:64], 'signature'

            def say(status, body, tree=0, pending=False):
                h = struct.pack('<4sHHIHHIIQIIQ', b'\xfeSMB', 64, charge, status, cmd, 0 if pending else 64, 1, 0, mid, 0, tree, 7) + bytes(16)
                self.request.sendall(struct.pack('>I', len(h) + len(body)) + h + body)
            error = struct.pack('<HHIB', 9, 0, 0, 0)
            if cmd == 0:
                kinds = struct.unpack('<%dH' % struct.unpack('<H', b[2:4])[0], b[36:36 + 2 * struct.unpack('<H', b[2:4])[0]])
                assert 0x210 in kinds
                say(0, struct.pack('<HHHH16sIIIIQQHHI', 65, 3, 0x210, 0, b'g' * 16, 4, 1 << 20, 1 << 20, 1 << 20, 0, 0, 128, 0, 0))
            elif cmd == 1:
                at, size = struct.unpack('<HH', b[12:16])
                t = q[at:at + size]
                m = t[t.index(b'NTLMSSP\0'):]
                if m[8] == 1:
                    info = b''.join(struct.pack('<HH', k, len(v)) + v for k, v in ((2, 'TEST'.encode('utf-16le')), (1, 'SERVER'.encode('utf-16le')), (7, struct.pack('<Q', 133500000000000000)))) + bytes(4)
                    self.challenge, target = b'12345678', 'TEST'.encode('utf-16le')
                    c = b'NTLMSSP\0' + struct.pack('<IHHII', 2, len(target), len(target), 56, struct.unpack('<I', m[12:16])[0]) + self.challenge + bytes(8) + struct.pack('<HHI', len(info), len(info), 56 + len(target)) + bytes(8) + target + info
                    c = b'\xa1\x81\x82' + b'\x30\x81\x80' + c  # (something around it, as SPNEGO's)
                    say(0xC0000016, struct.pack('<HHHH', 9, 0, 72, len(c)) + c)
                else:
                    part = lambda o: (lambda n, _, at: m[at:at + n])(*struct.unpack('<HHI', m[o:o + 8]))
                    nt, domain, user = part(20), part(28), part(36)
                    who = hmac.new(md4('secreto'.encode('utf-16le')), user.decode('utf-16le').upper().encode('utf-16le') + domain, 'md5').digest()
                    proof = hmac.new(who, self.challenge + nt[16:], 'md5').digest()
                    if user.decode('utf-16le') != 'ana' or proof != nt[:16]:
                        say(0xC000006D, error)
                    else:
                        say(0, struct.pack('<HHHH', 9, 0, 72, 0))
                        self.key = hmac.new(who, proof, 'md5').digest()
            elif cmd == 3:
                at, size = struct.unpack('<HH', b[4:8])
                name = q[at:at + size].decode('utf-16le')
                say(0, struct.pack('<HBBIII', 16, 1, 0, 0, 0, 0x1F01FF), 5) if name.endswith('\\games') else say(0xC00000CC, error)
            elif cmd == 5:
                at, size = struct.unpack('<HH', b[44:48])
                options, = struct.unpack('<I', b[40:44])
                p = local(q[at:at + size].decode('utf-16le').replace('\\', '/'))
                if not os.path.exists(p) or os.path.isdir(p) != bool(options & 1):
                    say(0xC0000034, error)
                else:
                    i = len(handles) + 1
                    handles[i] = p if os.path.isdir(p) else open(p, 'rb')
                    names[i] = False
                    say(0, struct.pack('<HBBI', 89, 0, 0, 1) + bytes(40) + struct.pack('<QIIQQII', os.path.getsize(p), 0x10 if os.path.isdir(p) else 0x80, 0, i, i, 0, 0))
            elif cmd == 6:
                say(0, struct.pack('<HHI', 60, 0, 0) + bytes(52))
            elif cmd == 14:
                i, = struct.unpack('<Q', b[8:16])
                if names[i]:
                    say(0x80000006, error)
                else:
                    names[i], r, v = True, b'', inside(handles[i])
                    for k, e in enumerate(v):
                        nm = e.name.encode('utf-16le')
                        x = bytes(32) + struct.pack('<QQII', e.stat().st_size, 0, 0x10 if e.is_dir() else 0x80, len(nm)) + nm
                        x += bytes(-len(x) % 8)
                        r += struct.pack('<II', 0 if k == len(v) - 1 else 8 + len(x), 0) + x
                    say(0, struct.pack('<HHI', 9, 72, len(r)) + r)
            elif cmd == 8:
                size, at, i = struct.unpack('<IQQ', b[4:24])
                assert charge == (size + 65535) // 65536
                f = handles[i]
                f.seek(at)
                d = f.read(size)
                if size > 500000:
                    say(0x103, error, pending=True)
                say(0, struct.pack('<HBBIII', 17, 80, 0, len(d), 0, 0) + d) if d else say(0xC0000011, error)


class Many(socketserver.ThreadingTCPServer):
    allow_reuse_address = daemon_threads = True
    request_queue_size = 32


for k, kind in enumerate((Nxn, Http, Ftp, Smb, Nfs)):
    threading.Thread(target=Many(('0.0.0.0', PORT + k), kind).serve_forever, daemon=True).start()
try:
    threading.Thread(target=Many(('0.0.0.0', 111), Nfs).serve_forever, daemon=True).start()
except OSError as e:
    print('no port mapper:', e)
ear = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
ear.bind(('0.0.0.0', PORT))
print('serving', ROOT, 'from', PORT, flush=True)
while True:
    d, who = ear.recvfrom(64)
    if d == b'NXN1?':
        ear.sendto(b'NXN1!' + struct.pack('<H', PORT), who)
