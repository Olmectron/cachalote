#!/usr/bin/env python3
"""Cuts a disc's image into parts that fit on a card in FAT32: python tools/split.py IMAGE [FOLDER] [--size MB]

FOLDER: where NAME.part0, NAME.part1... go (the image's own folder), the card's cachalote/games for one. The image stays as it is."""
import argparse
import os
import shutil
import sys

LIMIT = (4 << 30) - (64 << 10)  # (FAT32's files end one byte before 4 GB)


def pieces(size, each=LIMIT):
    """where each part starts, and its bytes"""
    return [(at, min(each, size - at)) for at in range(0, size, each)]


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('image')
    a.add_argument('folder', nargs='?')
    a.add_argument('--size', type=int, default=0, help='MB in each part, instead of the most FAT32 takes')
    a = a.parse_args()
    folder = a.folder or os.path.dirname(os.path.abspath(a.image))
    parts = pieces(os.path.getsize(a.image), a.size << 20 if a.size else LIMIT)
    if len(parts) < 2:
        sys.exit('It fits as it is: nothing was written.')
    os.makedirs(folder, exist_ok=True)
    if shutil.disk_usage(folder).free < os.path.getsize(a.image):
        sys.exit(f'There is not enough room in {folder}.')
    with open(a.image, 'rb') as f:
        for n, (at, size) in enumerate(parts):
            name = os.path.join(folder, f'{os.path.basename(a.image)}.part{n}')
            if os.path.exists(name):
                sys.exit(f'{name} exists already.')
            f.seek(at)
            with open(name, 'wb') as o:
                while size:
                    b = f.read(min(size, 8 << 20))
                    if not b:
                        sys.exit('The image ended before its size.')
                    o.write(b)
                    size -= len(b)
            print(name)


if __name__ == '__main__':
    main()
