# The reader of Wii U discs (wiiu/disc.cpp) against images made here, with keys made up: python3 tests/wiiudisc.py READER, READER being tests/wiiudisc.cpp built
import random, struct, subprocess, sys, tempfile
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

SECTOR, BLOCK = 0x8000, 0x10000
rnd = random.Random(7)
def fnv(b):
    h = 0xCBF29CE484222325
    for x in b: h = (h ^ x) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return '%016x' % h
some = lambda n: rnd.randbytes(n)

def aes(key, iv, data):
    e = Cipher(algorithms.AES(key), modes.CBC(iv)).encryptor()
    return e.update(data + bytes(-len(data) % 16)) + e.finalize()

def up(n, to): return (n + to - 1) // to * to

def table(files, kinds):  # files: {path: (bytes, cluster)}; kinds: how each cluster is. Gives the table and the clusters' bytes in clear
    parts = [bytearray() for _ in kinds]
    names, nodes = bytearray(b'\0'), []
    tree = {}
    for path, v in files.items():
        at = tree
        *folders, name = path.split('/')
        for f in folders: at = at.setdefault(f, {})
        at[name] = v
    def name_of(s):
        n = len(names); names.extend(s.encode() + b'\0'); return n
    def walk(name, what, parent):
        k = len(nodes)
        if isinstance(what, dict):
            nodes.append([1 << 24 | (name_of(name) if name else 0), parent, 0, 0, 0])
            for n, w in what.items(): walk(n, w, k)
            nodes[k][2] = len(nodes)
        else:
            data, c = what
            at = up(len(parts[c]), 32)
            parts[c].extend(bytes(at - len(parts[c])) + data)
            nodes.append([name_of(name), at // 32, len(data), 0, c])
    walk('', tree, 0)
    head = b'FST\0' + struct.pack('>II', 32, len(kinds)) + bytes(20)
    return head, parts, b''.join(struct.pack('>IIIHH', *n) for n in nodes) + names

def partition(files, kinds, key, title):
    head, parts, rest = table(files, kinds)
    size = len(head) + 32 * len(kinds) + len(rest)
    at = up(SECTOR + size, SECTOR)
    where, out = b'', bytearray()
    for c, (p, how) in enumerate(zip(parts, kinds)):
        if how == 2:  # 1 KB of sums, then the 63 KB, whose chain begins with one of them
            e = bytearray()
            for b in range(0, max(1, len(p)), BLOCK - 1024):
                sums, k = some(1024), b // (BLOCK - 1024)
                e += aes(key, bytes(16), sums) + aes(key, sums[k % 16 * 20:][:16], bytes(p[b:b + BLOCK - 1024]).ljust(BLOCK - 1024, b'\0'))
        elif title: e = aes(key, struct.pack('>H', c) + bytes(14), bytes(p))
        else: e = b''.join(aes(key, bytes(8) + struct.pack('>Q', b // BLOCK), bytes(p[b:b + BLOCK]).ljust(BLOCK, b'\0')) for b in range(0, max(1, len(p)), BLOCK))
        e = bytes(e).ljust(up(len(e), SECTOR), b'\0')
        where += struct.pack('>IIQIBBH', (at + len(out)) // SECTOR, len(e) // SECTOR, 0, 0, how, 0, 0) + bytes(8)
        out += e
    clear = struct.pack('>IIIIII', 0xCC93A4F5, SECTOR, 0, 0, 0, size) + bytes(SECTOR - 24)
    return (clear + aes(key, bytes(16), head + where + rest)).ljust(at, b'\0') + bytes(out)

disc, common, title, ident = some(16), some(16), some(16), bytes.fromhex('0005000012345600')
ticket = bytearray(0x350)
ticket[0x1BF:0x1CF], ticket[0x1DC:0x1E4] = aes(common, ident + bytes(8), title), ident
files = {'code/app.xml': (b'<app/>', 1), 'code/program.rpx': (some(300001), 1), 'content/small': (b'one', 2), 'content/none': (b'', 2), 'content/a/large': (some(1500000), 2),
         'content/a/b/zeros': (bytes(900000), 3), 'content/z': (some(70000), 3), 'meta/meta.xml': (b'<menu/>', 1)}
parts = [('SI', partition({'00/title.tik': (some(0x350), 1), '01/title.tik': (bytes(ticket), 1), '01/title.tmd': (some(3000), 1)}, [0, 0], disc, False)),
         ('GM' + ident.hex().upper(), partition(files, [0, 0, 2, 0], title, True))]
image, says = bytearray(0x20000), bytearray(SECTOR)
struct.pack_into('>I', says, 0, 0xCCA6E67B), struct.pack_into('>I', says, 0x1C, len(parts))
for k, (name, data) in enumerate(parts):
    says[0x800 + 0x80 * k:0x800 + 0x80 * k + len(name)] = name.encode()
    struct.pack_into('>I', says, 0x800 + 0x80 * k + 0x20, len(image) // SECTOR)
    image += data
image[0x18000:0x20000] = aes(disc, bytes(16), bytes(says))
image += bytes(SECTOR * 5)

with tempfile.TemporaryDirectory() as d:
    open(d + '/whole.wud', 'wb').write(image), open(d + '/packed.key', 'wb').write(disc), open(d + '/nokey.wud', 'wb').write(image)
    seen, order, data = {}, [], b''
    for p in range(0, len(image), SECTOR):
        s = bytes(image[p:p + SECTOR])
        if s not in seen: seen[s] = len(seen); data += s
        order.append(seen[s])
    head = b'WUX0\x2e\xd0\x99\x10' + struct.pack('<IIQQ', SECTOR, 0, len(image), 0) + struct.pack('<%dI' % len(order), *order)
    open(d + '/packed.wux', 'wb').write(head.ljust(up(len(head), SECTOR), b'\0') + data)
    want = sorted('%s %d %s' % (p, len(b), fnv(b)) for p, (b, _) in files.items())
    ask = lambda name: subprocess.run([sys.argv[1], d + '/' + name, d], capture_output=True, text=True).stdout.splitlines()
    print('no key:', *ask('nokey.wud'))
    print('no common key:', *ask('packed.wux'))
    open(d + '/wiiu-keys.txt', 'w').write('# made up\n%s the disc\n%s common\n' % (disc.hex(), common.hex().upper()))
    for name in ('whole.wud', 'packed.wux'):
        got = ask(name)
        print(name, 'right' if sorted(got) == want else 'WRONG:\n' + '\n'.join(got))
        if sorted(got) != want: sys.exit(1)
    # as wudump leaves one, and with all the keys in a file with Cemu's name, a thousand that aren't before them
    import os
    for name in ('dump', 'cemu', 'none'): os.mkdir(d + '/' + name)
    for f, b in (('game.wud', image), ('game.key', disc), ('common.key', common)): open(d + '/dump/' + f, 'wb').write(b)
    open(d + '/cemu/keys.txt', 'w').write('# made up\r\n' + ''.join('%s # another\r\n' % some(16).hex() for _ in range(1000)) + '%s # common\r\n%s # the disc\r\n' % (common.hex(), disc.hex()))
    for name, home in (('dump/game.wud', 'none'), ('nokey.wud', 'cemu')):
        got = subprocess.run([sys.argv[1], d + '/' + name, d + '/' + home], capture_output=True, text=True).stdout.splitlines()
        print(name, 'right' if sorted(got) == want else 'WRONG:\n' + '\n'.join(got))
        if sorted(got) != want: sys.exit(1)
