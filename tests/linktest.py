# linktest.py HOST SECONDS OUT [buttons at each second, as numbers]: Toronja Link's part, for tests: says hello, sends what's held (and a touch in the last
# second), puts the pictures together and keeps the last one, OUT.jpg
import socket, struct, sys, time
host, seconds, out, keys = sys.argv[1], float(sys.argv[2]), sys.argv[3], [int(x, 0) for x in sys.argv[4:]]
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setblocking(False); s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
t0 = time.time(); hello = sent = 0; seq = newest = whole = sounds = 0; parts = {}; last = b''; welcome = status = None
while time.time() - t0 < seconds:
    now = time.time() - t0
    if now >= hello: s.sendto(b'DKGS\x01' + bytes([1, 70, 30, 1]), (host, 28300)); hello = now + 1
    if welcome and now >= sent:
        seq += 1; sent = now + .008; b = keys[int(now)] if int(now) < len(keys) else 0; touch = now > seconds - 1
        s.sendto(b'DKGS\x02' + struct.pack('<IIhhBHHhhIB6fHBHH', seq, b, 0, 0, touch, 80, 60, 0, 0, newest, 1, 0, 0, -1, 0, 0, 0, whole & 65535, int(touch), 80, 60), (host, 28300))
    try:
        while True:
            d = s.recv(2048); k = d[4]
            if k == 4: welcome = struct.unpack('<HHB', d[5:10])
            if k == 7: status = tuple(d[5:8])
            if k == 6: sounds += struct.unpack('<H', d[9:11])[0]
            if k == 3:
                f, c, n, size, w, h, scr = struct.unpack('<IHHIHHB', d[5:22]); newest = max(newest, f)
                p = parts.setdefault(f, {}); p[c] = d[22:]
                if len(p) == n: whole += 1; last = b''.join(p[j] for j in range(n)); assert len(last) == size; parts = {}
    except BlockingIOError: time.sleep(.001)
open(out + '.jpg', 'wb').write(last)
print('welcome %s, status %s, %d pictures whole of %d, %d frames of sound, the last %d bytes' % (welcome, status, whole, newest, sounds, len(last)))
