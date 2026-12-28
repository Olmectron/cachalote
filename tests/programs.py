"""The Wii U games' programs for the chip, given to the Switch 2's compiler on a PC: each must be taken, with the first lines the console's painter puts.

  python3 tests/programs.py FOLDER [UAM2]

FOLDER: texts, as the PC's runner leaves them (SHADERS=folder cachalote-u game ...): *.vert, *.frag and *.geom.
UAM2: the compiler of https://github.com/ouncebrew/uam2 at the commit third_party/uam2rt says, with its uam2_zero_wins taken from UAM2_ZERO_WINS (or without).
"""
import collections
import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile
import time


def head():
    """k_head and k_helpers, from the painter itself"""
    t = open(os.path.join(os.path.dirname(__file__), '..', 'wiiu', 'switch', 'paint_dk.cpp'), encoding='utf-8').read()
    first = re.search(r'k_head = R"\((.*?)\)";', t, re.S).group(1)
    helpers, part = [], t[t.index('k_helpers[] = {'):]
    part = part[:part.index('};\n')] if '"}};' not in part else part[:part.index('"}};') + 1]
    for m in re.finditer(r'\{"(\w+\()", (?:R"\((.*?)\)"|"((?:[^"\\]|\\.)*)")', part, re.S):
        helpers.append((m[1], m[2] if m[2] is not None else m[3].replace('\\n', '\n')))
    return first, helpers


def main():
    folder, uam2 = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else 'uam2'
    first, helpers = head()
    texts = []
    for f in sorted(os.listdir(folder)):
        kind = next((k for k in ('vert', 'frag', 'geom') if f.endswith('.' + k)), None)
        if kind:
            texts.append((f, kind))
    out = tempfile.mkdtemp()

    def one(x):
        f, kind = x
        s = open(os.path.join(folder, f)).read()
        if '#version' not in s:
            s = first + ''.join(h for name, h in helpers if name in s) + s
        a, b = os.path.join(out, f + '.glsl'), os.path.join(out, f + '.dksh')
        open(a, 'w').write(s)
        t0 = time.time()
        r = subprocess.run([uam2, '-s', kind, '-o', b, a], capture_output=True, text=True, errors='replace', env={**os.environ, 'UAM2_ZERO_WINS': '1'})
        good = r.returncode == 0 and os.path.exists(b) and os.path.getsize(b) > 0
        size = os.path.getsize(b) if good else 0
        for p in (a, b):
            if os.path.exists(p):
                os.remove(p)
        return f, kind, good, size, time.time() - t0, (r.stdout + r.stderr).strip()

    count, bad, most, took = collections.Counter(), 0, 0, []
    with concurrent.futures.ThreadPoolExecutor(int(os.environ.get('JOBS', 3))) as pool:
        for f, kind, good, size, t, said in pool.map(one, texts):
            count[kind] += 1
            most = max(most, size)
            took.append(t)
            if not good:
                bad += 1
                if bad <= 8:
                    print(f'{f}: {said[:600] or "nothing said"}')
    print(f'{len(texts)} programs ({", ".join(f"{n} {k}" for k, n in count.items())}), {bad} refused; the largest {most} bytes; {sum(took) / max(1, len(took)) * 1000:.0f} ms each, {max(took, default=0) * 1000:.0f} at most')
    sys.exit(bad != 0)


main()
