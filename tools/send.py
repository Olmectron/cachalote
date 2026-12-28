#!/usr/bin/env python3
"""Sends games to the console by the network, with Toronja Transfer open there: python tools/send.py ADDRESS FILE... [--to FOLDER]

ADDRESS: the one Toronja Transfer shows. FILE: a game, or a folder (a Wii U game's). They go to /cachalote/games, or to another folder of the card.
A file of 4 GB or more goes in parts (NAME.part0, NAME.part1...), which any card takes: the list shows them as one game. What's there already, with the same size, isn't sent again."""
import argparse
import os
import socket
import struct
import sys
import time
import zlib

from split import LIMIT, pieces

PORT, PING, PUT, STAT = 28302, 0, 2, 9


class Card:
    def __init__(self, address):
        self.s = socket.create_connection((address, PORT), 10)
        self.s.settimeout(120)

    def take(self, n):
        b = bytearray()
        while len(b) < n:
            got = self.s.recv(n - len(b))
            if not got:
                raise OSError('the console closed the connection')
            b += got
        return bytes(b)

    def said(self):
        if self.take(1) != b'\0':
            raise OSError(self.take(struct.unpack('<H', self.take(2))[0]).decode('utf-8', 'replace'))

    def ask(self, op, path, more=b''):
        p = path.encode()
        self.s.sendall(b'TTX1' + bytes([op]) + struct.pack('<H', len(p)) + p + more)
        self.said()

    def free(self):
        self.ask(PING, '/')
        free, _, n = struct.unpack('<QQH', self.take(18))
        self.take(n)
        return free

    def size(self, path):
        """-1: there's no such file"""
        self.ask(STAT, path)
        kind, size, _ = struct.unpack('<BQQ', self.take(17))
        return size if kind == 1 else -1

    def put(self, f, size, path, tell):
        self.ask(PUT, path, struct.pack('<Q', size))
        crc = done = 0
        while done < size:
            b = f.read(min(size - done, 1 << 20))
            if not b:
                raise OSError('the file ended before its size')
            self.s.sendall(b)
            crc, done = zlib.crc32(b, crc), done + len(b)
            tell(done)
        self.said()
        if struct.unpack('<I', self.take(4))[0] != crc:
            raise OSError("what was written isn't what was sent: send it again")


def files(names, to):
    """each file here, where it starts, its bytes, and its name there"""
    for name in names:
        base = os.path.dirname(os.path.abspath(name))
        if not os.path.exists(name):
            sys.exit(f'{name}: there is no such file.')
        inside = [os.path.join(d, f) for d, _, fs in os.walk(name) for f in sorted(fs)] if os.path.isdir(name) else [name]
        for f in inside:
            there, size = to + '/' + os.path.relpath(os.path.abspath(f), base).replace(os.sep, '/'), os.path.getsize(f)
            parts = pieces(size) if size > LIMIT else [(0, size)]
            for n, (at, bytes_) in enumerate(parts):
                yield f, at, bytes_, there + (f'.part{n}' if len(parts) > 1 else '')


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('address')
    a.add_argument('file', nargs='+')
    a.add_argument('--to', default='/cachalote/games')
    a = a.parse_args()
    all_ = list(files(a.file, '/' + a.to.strip('/')))
    try:
        card = Card(a.address)
    except OSError as e:
        sys.exit(f'{a.address} does not answer ({e}). Is Toronja Transfer open there, and are both in the same network?')
    try:
        all_ = [x for x in all_ if card.size(x[3]) != x[2]]
        need, free = sum(x[2] for x in all_), card.free()
        if need > free:
            sys.exit(f'There is not enough room on the card: {need / 1e9:.1f} GB to send, {free / 1e9:.1f} free.')
        for f, at, size, there in all_:
            began, shown = time.time(), [0.0]

            def tell(done):
                now = time.time()
                if now - shown[0] > .5 or done == size:
                    shown[0] = now
                    print(f'\r{there}: {done * 100 // max(size, 1)}%, {done / 1e6 / max(now - began, .001):.0f} MB/s   ', end='', flush=True)
            with open(f, 'rb') as o:
                o.seek(at)
                card.put(o, size, there, tell)
            print()
    except OSError as e:
        sys.exit(f'\nIt stopped: {e}')
    print(f'{len(all_)} sent.' if all_ else 'All of it was there already.')


if __name__ == '__main__':
    main()
