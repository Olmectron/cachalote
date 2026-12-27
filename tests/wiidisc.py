# The reader of encrypted Wii discs and of the shop's titles (src/disc/disc.cpp, wad.cpp) against images made here, with a common key made up: python3 tests/wiidisc.py READER [READER..], each being
# tests/wiidisc.cpp built. Or: python3 tests/wiidisc.py make PROGRAM.dol FOLDER, a disc that starts that program, as .iso and .wbfs, and its common.key
import hashlib, os, random, struct, subprocess, sys, tempfile
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

CLUSTER, DATA, SECTORS = 0x8000, 0x7C00, 143432 * 2
rnd = random.Random(11)
some = lambda n: rnd.randbytes(n)
up = lambda n, to: (n + to - 1) // to * to

def fnv(b):
    h = 0xCBF29CE484222325
    for x in b: h = (h ^ x) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return h

def aes(key, iv, data):
    e = Cipher(algorithms.AES(key), modes.CBC(iv)).encryptor()
    return e.update(data) + e.finalize()

def inside(program, extra):  # the game's partition in clear: header, program, list of files, one file
    d = bytearray(0x2500)
    d[:6], d[0x20:0x29] = b'TSTE01', b'A made up'
    struct.pack_into('>I', d, 0x18, 0x5D1C9EA3)
    dol = len(d); d += program; d += bytes(up(len(d), 0x100) - len(d))
    fst, names = len(d), b'\0one.bin\0'
    data = up(fst + 24 + len(names), 0x100)
    d += struct.pack('>IIIIII', 1 << 24, 0, 2, 1, data >> 2, len(extra)) + names
    d += bytes(data - len(d)) + extra
    struct.pack_into('>IIII', d, 0x420, dol >> 2, fst >> 2, (24 + len(names) + 3) >> 2, (24 + len(names) + 3) >> 2)
    return bytes(d)

def whole(clear, common, where):  # the disc: its header, where its partitions are, the game's after another one, with its ticket and its clusters
    title, ident, part, data = some(16), b'\0\1\0\0TSTE', 0x50000 + where, 0x20000
    at = bytearray(part + data)
    at[:6], at[0x20:0x29] = b'TSTE01', b'A made up'
    struct.pack_into('>I', at, 0x18, 0x5D1C9EA3)
    struct.pack_into('>II', at, 0x40000, 2, 0x40020 >> 2)
    struct.pack_into('>IIII', at, 0x40020, 0x48000 >> 2, 1, part >> 2, 0)  # (an update's first, that isn't the one)
    at[part + 0x1BF:part + 0x1CF], at[part + 0x1DC:part + 0x1E4] = aes(common, ident + bytes(8), title), ident
    struct.pack_into('>II', at, part + 0x2B8, data >> 2, up(len(clear), DATA) // DATA * CLUSTER >> 2)
    for k in range(0, len(clear), DATA):
        sums = aes(title, bytes(16), some(0x400))
        at += sums + aes(title, sums[0x3D0:0x3E0], clear[k:k + DATA].ljust(DATA, b'\0'))
    return bytes(at)

def wbfs(iso, shift=21):  # as the makers of these files leave them: the blocks nobody wrote left out
    block = 1 << shift
    count = up(SECTORS * CLUSTER, block) // block
    table, out = [], bytearray()
    for k in range(count):
        b = iso[k * block:(k + 1) * block]
        table.append(1 + len(out) // block if b.strip(b'\0') else 0)
        if table[-1]: out += b.ljust(block, b'\0')
    head = b'WBFS' + struct.pack('>IBB', (block + len(out)) >> 9, 9, shift) + bytes(2) + b'\1'
    return (head.ljust(0x200, b'\0') + iso[:0x100] + struct.pack('>%dH' % count, *table)).ljust(block, b'\0') + bytes(out)

def ciso(iso, block=1 << 20):
    has = [bool(iso[k:k + block].strip(b'\0')) for k in range(0, len(iso), block)]
    return (b'CISO' + struct.pack('<I', block) + bytes(has)).ljust(0x8000, b'\0') + b''.join(iso[k * block:(k + 1) * block].ljust(block, b'\0') for k, h in enumerate(has) if h)

def wad(contents, common, first):  # one of the shop's titles: certificates, ticket, the list of its contents, and each of them
    title, ident = some(16), b'\0\1\0\1WTST'
    ticket, tmd = bytearray(0x2A4), bytearray(0x1E4)
    ticket[0x1BF:0x1CF], ticket[0x1DC:0x1E4] = aes(common, ident + bytes(8), title), ident
    tmd[0x18C:0x194], tmd[0x198:0x19A] = ident, b'01'
    struct.pack_into('>HH', tmd, 0x1DE, len(contents), first)
    for k, b in enumerate(contents): tmd += struct.pack('>IHHQ', 0x10 + k, k, 1, len(b)) + hashlib.sha1(b).digest()
    certs, foot = some(0xA00), some(0x40)
    parts = [struct.pack('>IHHIIIIII', 32, 0x4973, 0, len(certs), 0, len(ticket), len(tmd), sum(up(up(len(b), 16), 64) for b in contents), len(foot)), certs, bytes(ticket), bytes(tmd)]
    parts += [aes(title, struct.pack('>H', k) + bytes(14), b.ljust(up(len(b), 16), b'\0')) for k, b in enumerate(contents)]
    return b''.join(p.ljust(up(len(p), 64), b'\0') for p in parts) + foot

if sys.argv[1] == 'make':
    common = some(16)
    iso = whole(inside(open(sys.argv[2], 'rb').read(), some(100000)), common, 0)
    for name, b in (('made up.iso', iso), ('made up.wbfs', wbfs(iso)), ('common.key', common)): open(os.path.join(sys.argv[3], name), 'wb').write(b)
    sys.exit()

wrong = done = 0
with tempfile.TemporaryDirectory() as d:
    for where, size in ((0, 300001), (0x380000, 5000003)):  # (the second leaves blocks out between the table and the game)
        common = some(16)
        clear = inside(some(0x5000), some(size))
        iso = whole(clear, common, where)
        one = clear[-size:]
        want = 'TSTE01 Wii A made up, %016x %d, one.bin %d %016x' % (fnv(clear), sum(clear), len(one), fnv(one))
        files = {'a.iso': iso, 'a.ciso': ciso(iso), 'a.wbfs': wbfs(iso), 'b.wbfs': wbfs(iso, 23)}
        # (cut in two, as for a card that takes no file so large)
        files['p.iso.part0'], files['p.iso.part1'] = iso[:len(iso) // 3], iso[len(iso) // 3:]
        b = files['a.wbfs']; files['w.wbfs'], files['w.wbf1'] = b[:len(b) // 2], b[len(b) // 2:]
        for n, b in files.items(): open(d + '/' + n, 'wb').write(b)
        open(d + '/key', 'wb').write(common), open(d + '/other', 'wb').write(some(16)), open(d + '/short', 'wb').write(common[:15])
        for reader in sys.argv[1:]:
            ask = lambda n, key='key': subprocess.run([*reader.split(), d + '/' + n, d + '/' + key, str(len(clear))], capture_output=True, text=True).stdout.strip()
            for n in files:
                if n in ('p.iso.part1', 'w.wbf1'): continue
                got = ask(n); done += 1
                if got != want: wrong += 1; print(n, 'WRONG:', got, 'and not', want)
            for key, says in (('other', "The common key given doesn't open this disc."), ('short', 'Wii discs are encrypted'), ('none', 'Wii discs are encrypted')):
                got = ask('a.wbfs', key); done += 1
                if not got.startswith(says): wrong += 1; print(key, 'WRONG:', got)
    contents = [some(70001), some(200000), some(16), some(33333)]
    open(d + '/a.wad', 'wb').write(wad(contents, common, 1))
    says = lambda k: '%d %016x' % (len(contents[k]), fnv(contents[k]))
    want = 'opening.bnr %s, 00000011.app %s, 00000012.app %s, 00000013.app %s' % tuple(says(k) for k in range(4))
    for reader in sys.argv[1:]:
        for key, expected in (('key', want), ('other', "The common key given doesn't open this one."), ('none', "What the Wii's shop sold is encrypted")):
            got = subprocess.run([*reader.split(), d + '/a.wad', d + '/' + key, '0'], capture_output=True, text=True).stdout.strip(); done += 1
            if expected not in got: wrong += 1; print('a.wad', key, 'WRONG:', got, 'and not', expected)
print('encrypted discs and titles: %d of %d right' % (done - wrong, done))
sys.exit(wrong != 0)
