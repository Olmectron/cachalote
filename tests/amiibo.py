# amiibo.py PROGRAM: runs tests/amiibo.cpp's with a made up figure (none of anybody's), and is Toronja Link for it, with another figure on its reader
import os, socket, struct, subprocess, sys, tempfile, time
def figure(uid, area=None):
    a = bytearray(0x298)
    a[0x40:0x48] = struct.pack('<HBBHH', 2025, 12, 31, 300, 0)
    a[0x80:0xE0] = bytes(range(0x60)); a[0xE8:0xEC] = struct.pack('<HBB', 2024, 5, 17); a[0xEC:0xF0] = 'Ab'.encode('utf-16le'); a[0x18E] = 1
    if area: a[0x18E] = 3; a[0x188:0x18C] = struct.pack('<I', area); a[0x1C0:0x298] = bytes([0xA5]) * 0xD8
    return bytes(a) + uid + struct.pack('<HBBHB', 0x0201, 3, 1, 0x1234, 9)
if __name__ == '__main__':
    d = tempfile.mkdtemp(); f = os.path.join(d, 'figure.bin'); open(f, 'wb').write(figure(bytes(range(4, 8)) + b'\x05\x06\x07'))
    p = subprocess.Popen([sys.argv[1], f, 'link'], stderr=open(os.path.join(d, 'log'), 'w'))
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(.02); host = ('127.0.0.1', 28300)
    hello = 0; wanted = sent = False; asked = answered = 0; there = figure(bytes(range(4, 8)) + b'\x05\x06\x07', 0xCAFE0001); began = {}
    while p.poll() is None:
        if time.time() > hello: hello = time.time() + 1; s.sendto(b'DKGS\x01' + bytes([1, 80, 30, 1]), host)
        try: b, _ = s.recvfrom(2048)
        except (TimeoutError, ConnectionError, socket.timeout): continue
        if b[4] == 7:
            if not b[5] & 1: sent = False
            elif not sent: sent = True; [s.sendto(b'DKGS\x08' + there, host) for _ in range(3)]
        if b[4] == 9:
            n, create, whose, uid, size = struct.unpack('<IBI7sH', b[5:23]); asked += 1
            began.setdefault(n, time.time())
            if time.time() - began[n] < .7: continue  # (it takes its time, and is asked again meanwhile)
            r = 1 if uid != there[0x298:0x29F] else 5 if create else 3 if struct.pack('<I', whose) != there[0x188:0x18C] else 0
            if not r: there = there[:0x1C0] + b[23:23 + size].ljust(0xD8, b'\0') + there[0x298:]
            answered += 1; s.sendto(b'DKGS\x0a' + struct.pack('<IB', n, r), host)
    print('the other console was asked to write %d times, and answered %d; what it has now %s' % (asked, answered, 'is right' if there[0x1C0:0x298] == bytes(k ^ 0x5A for k in range(0xD8)) else 'is WRONG'))
    if p.returncode: print(open(os.path.join(d, 'log')).read()[-3000:])
    sys.exit(p.returncode)
