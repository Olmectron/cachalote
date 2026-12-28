# wua.py OUT.wua FOLDER..: a .wua of a Wii U game's own folders (each with code, content and meta, decrypted): the game's, and its update's if there's one.
# Which each is, code/app.xml says. Needs the zstandard module
import hashlib, os, re, struct, sys, threading
from concurrent.futures import ThreadPoolExecutor

import zstandard

BLOCK = 65536


class Node:
    def __init__(s, name): s.name, s.sub, s.path, s.size, s.at = name, {}, None, 0, 0

    def add(s, parts, path, size):
        n = s
        for p in parts: n = n.sub.setdefault(p.lower(), Node(p))
        n.path, n.size = path, size


def title(folder):
    with open(os.path.join(folder, 'code', 'app.xml'), encoding='utf-8') as f: x = f.read()
    of = lambda k: re.search(r'<%s [^>]*>([^<]*)<' % k, x)[1]
    return '%s_v%d' % (of('title_id').lower(), int(of('title_version'), 16))  # (hexBinary, both)


def main(out, folders):
    top = Node('')
    for f in folders:
        t = title(f)
        print(t)
        for d, _, names in os.walk(f):
            for n in names:
                p = os.path.join(d, n)
                top.add([t] + os.path.relpath(p, f).replace('\\', '/').split('/'), p, os.path.getsize(p))
    files, at = [], 0

    def lay(n):  # files one after another, as a tree is walked
        nonlocal at
        for k in sorted(n.sub):
            c = n.sub[k]
            if c.path is None: lay(c)
            else: c.at, at = at, at + c.size; files.append(c)
    lay(top)

    def blocks():
        have = b''
        for c in files:
            with open(c.path, 'rb') as f:
                while b := f.read(BLOCK - len(have)):
                    have += b
                    if len(have) == BLOCK: yield have; have = b''
        if have: yield have.ljust(BLOCK, b'\0')

    mine = threading.local()

    def pack(b):
        if not hasattr(mine, 'z'): mine.z = zstandard.ZstdCompressor(level=6)
        c = mine.z.compress(b)
        return c if len(c) < BLOCK else b
    sizes, h = [], hashlib.sha256()
    with open(out, 'wb') as o, ThreadPoolExecutor(4) as pool:
        put = lambda b: (o.write(b), h.update(b))
        waiting, all_of = [], (at + BLOCK - 1) // BLOCK
        for b in blocks():
            waiting.append(pool.submit(pack, b))
            if len(waiting) > 64: c = waiting.pop(0).result(); put(c); sizes.append(len(c))
            if len(sizes) % 4096 == 4095: print('%d of %d' % (len(sizes) + 1, all_of), flush=True)
        for w in waiting: c = w.result(); put(c); sizes.append(len(c))
        put(b'\0' * (-o.tell() % 8))
        parts = [(0, o.tell())]

        def part(b): parts.append((o.tell(), len(b))); put(b)
        places, from_ = [], 0
        for k in range(0, len(sizes), 16):  # sixteen by one place, and each one's size less one
            s = sizes[k:k + 16]
            places.append(struct.pack('>Q16H', from_, *([x - 1 for x in s] + [0] * (16 - len(s)))))
            from_ += sum(s)
        part(b''.join(places))
        names, where, line, tree = bytearray(), {}, [top], []
        for n in line:  # the tree, a level after another: each folder's are together, sorted by name without regard to case
            if n.name not in where:
                where[n.name], b = len(names), n.name.encode()
                names += (bytes([len(b)]) if len(b) < 128 else bytes([len(b) & 127 | 128, len(b) >> 7])) + b
            w = where[n.name] if n is not top else 0x7FFFFFFF
            if n.path is None: tree.append(struct.pack('>IIII', w, len(line), len(n.sub), 0)); line += [n.sub[k] for k in sorted(n.sub)]
            else: tree.append(struct.pack('>IIII', w | 1 << 31, n.at & 0xFFFFFFFF, n.size & 0xFFFFFFFF, n.at >> 32 | (n.size >> 32) << 16))
        part(bytes(names)), part(b''.join(tree)), part(b''), part(b'')
        end = o.tell() + 144
        foot = b''.join(struct.pack('>QQ', *p) for p in parts)
        tail = struct.pack('>QII', end, 0x61BF3A01, 0x169F52D6)
        h.update(foot + b'\0' * 32 + tail)
        o.write(foot + h.digest() + tail)
    print('%d files, %.0f MB, %.0f packed' % (len(files), at / 1e6, end / 1e6))


if __name__ == '__main__':
    if len(sys.argv) < 3: sys.exit(__doc__ or 'wua.py OUT.wua FOLDER..')
    main(sys.argv[1], sys.argv[2:])
