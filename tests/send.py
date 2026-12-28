# tools/send.py against a card made up here, by the protocol of Toronja Transfer: python3 tests/send.py
import os, socket, struct, subprocess, sys, tempfile, threading, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + '/../tools')
import send, split
card, room, spoil = {}, [1 << 40], [False]
def serve(c):
    f = c.makefile('rb')
    while f.read(4) == b'TTX1':
        op, n = struct.unpack('<BH', f.read(3)); path = f.read(n).decode()
        if op == send.PING: c.sendall(b'\0' + struct.pack('<QQH', room[0], 1 << 40, 4) + b'made')
        elif op == send.STAT: c.sendall(b'\0' + struct.pack('<BQQ', path in card, len(card.get(path, b'')), 0))
        elif op == send.PUT:
            size = struct.unpack('<Q', f.read(8))[0]
            if '/no/' in path: c.sendall(b'\1' + struct.pack('<H', 7) + b'no room'); break
            c.sendall(b'\0'); card[path] = f.read(size); c.sendall(b'\0' + struct.pack('<I', zlib.crc32(card[path]) ^ spoil[0]))
    c.close()
s = socket.create_server(('127.0.0.1', 0)); send.PORT = s.getsockname()[1]
threading.Thread(target=lambda: [threading.Thread(target=serve, args=(s.accept()[0],), daemon=True).start() for _ in iter(int, 1)], daemon=True).start()
wrong = 0
def run(*a):
    sys.argv = ['send.py', '127.0.0.1', *a]
    try: send.main()
    except SystemExit as e: return str(e.code)
    return ''
def is_(what, ok):
    global wrong
    wrong += not ok; print('ok   ' if ok else 'WRONG', what)
with tempfile.TemporaryDirectory() as d:
    big, small = os.urandom(300000), os.urandom(1000)
    os.makedirs(d + '/a game/code'); open(d + '/big ñ.rvz', 'wb').write(big); open(d + '/a game/code/x.rpx', 'wb').write(small); open(d + '/a game/none', 'wb').close()
    is_('a game and a folder', not run(d + '/big ñ.rvz', d + '/a game') and card == {'/cachalote/games/big ñ.rvz': big, '/cachalote/games/a game/code/x.rpx': small, '/cachalote/games/a game/none': b''})
    card['/cachalote/games/big ñ.rvz'] = b'cut'; card['/cachalote/games/a game/none'] = b''; run(d + '/big ñ.rvz', d + '/a game'); is_('what was cut goes again', card['/cachalote/games/big ñ.rvz'] == big)
    card.clear(); send.LIMIT, send.pieces = 100000, lambda n: split.pieces(n, 100000)
    run(d + '/big ñ.rvz', '--to', 'more/'); is_('in parts, to another folder', sorted(card) == ['/more/big ñ.rvz.part%d' % k for k in range(3)] and b''.join(card[k] for k in sorted(card)) == big)
    is_('the console says no', 'no room' in run(d + '/big ñ.rvz', '--to', 'x/no'))
    room[0] = 10; is_('no room', 'not enough room' in run(d + '/big ñ.rvz', '--to', 'y')); room[0] = 1 << 40
    spoil[0] = True; is_('spoilt on the way', 'send it again' in run(d + '/big ñ.rvz', '--to', 'z'))
    send.PORT = 1; is_('nobody there', 'does not answer' in run(d + '/big ñ.rvz')); is_('no such file', 'no such file' in run(d + '/other'))
sys.exit(wrong)
