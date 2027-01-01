"""Cachalote for a PC: the console's own program (switch/main.cpp, src), compiled over desktop/nx, which stands for the console's library, with the translator
writing x86-64 code instead of AArch64's. Windows, with MinGW-w64:

    python desktop/build.py [--out <folder>] [--work <folder>] [--jobs <n>]

C:/msys64/mingw64/bin is where the compiler is looked for first, then the PATH. The program is one file, with no libraries beside it."""
import argparse, concurrent.futures, glob, hashlib, os, re, subprocess, sys

ROOT = os.path.abspath(os.path.dirname(__file__) + '/..').replace('\\', '/')
HERE = ROOT + '/desktop'
LEFT_OUT = {'src/gx/paint_dk.cpp', 'src/input/link.cpp', 'src/icon/package.cpp', 'n64/make_a64.cpp', 'n64/rsp_a64.cpp'}  # the console's own graphics; and desktop/left_out.cpp says the rest
LIBRARIES = ['-lz', '-lopengl32', '-lgdi32', '-luser32', '-lwinmm', '-lxinput9_1_0', '-lole32', '-luuid', '-ldwmapi', '-lshell32']


def write(path, text):
    if not os.path.exists(path) or open(path, encoding='utf-8').read() != text:
        open(path, 'w', encoding='utf-8', newline='\n').write(text)


def gl_list(work, sources):
    """OpenGL's functions that are called and Windows' library hasn't got: desktop/nx/GL/glcorearb.h has them as pointers"""
    calls = set()
    for s in sources:
        calls |= set(re.findall(r'\b(gl[A-Z]\w*)\b', open(s, encoding='utf-8').read()))
    include = subprocess.run(['g++', '-x', 'c++', '-E', '-M', '-'], input='#include <GL/glcorearb.h>\n', capture_output=True, text=True, check=True).stdout
    header = open(re.search(r'\S*glcorearb\.h', include).group(0), encoding='utf-8').read()
    old = set(re.findall(r'\b(gl\w+)\s*\(', open(re.search(r'\S*glcorearb\.h', include).group(0).replace('glcorearb.h', 'gl.h'), encoding='utf-8').read()))
    has = {c for c in calls if f'PFN{c.upper()}PROC' in header}
    write(work + '/gl_list.h', ''.join(f'X({c}, PFN{c.upper()}PROC)\n' for c in sorted(has)))
    write(work + '/gl_names.h', ''.join(f'#define {c} p_{c}\n' for c in sorted(has)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', default=ROOT + '/out/windows')
    ap.add_argument('--work', default=ROOT + '/build/windows')
    ap.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 4) // 2))
    ap.add_argument('--console', action='store_true', help='(for tests) with a text window')
    a = ap.parse_args()
    if os.path.isdir('C:/msys64/mingw64/bin'):  # (first: another g++ in the PATH may not be MinGW's)
        os.environ['PATH'] = 'C:\\msys64\\mingw64\\bin;' + os.environ['PATH']
    os.makedirs(a.work, exist_ok=True)
    os.makedirs(a.out, exist_ok=True)
    slashes = lambda v: [p.replace('\\', '/') for p in sorted(v)]
    sources = [s for s in slashes(glob.glob(ROOT + '/src/*/*.cpp') + glob.glob(ROOT + '/n64/*.cpp')) if not s.startswith(ROOT + '/src/places/') and s[len(ROOT) + 1:] not in LEFT_OUT]
    sources += [f'{ROOT}/{n}' for n in ('switch/main.cpp', 'switch/feel.cpp', 'wiiu/about.cpp', 'wiiu/zar.cpp', 'wiiu/disc.cpp')] + slashes(glob.glob(HERE + '/*.cpp'))
    gl_list(a.work, [s for s in sources if '/src/gx/' in s or s.endswith(('main.cpp', 'window.cpp'))])
    everything = hashlib.sha1()
    for s in slashes(glob.glob(ROOT + '/src/**/*.*', recursive=True) + glob.glob(ROOT + '/n64/*.*')):
        everything.update(open(s, 'rb').read())
    write(a.work + '/build_id.cpp', f'extern const char k_build[]; const char k_build[] = "{everything.hexdigest()[:16]}";\n')
    sources.append(a.work + '/build_id.cpp')
    flags = ['g++', '-std=gnu++20', '-O2', '-Wall', '-Wno-parentheses', '-Wno-unused-value', '-Wno-format', '-Wno-attributes', '-Wno-enum-compare', '-Wno-invalid-offsetof', '-Wno-address', '-Wno-array-bounds', '-Wno-stringop-overflow', '-ffp-contract=off', '-march=x86-64-v2', '-ffunction-sections', '-fdata-sections', f'-ffile-prefix-map={ROOT}/=',
             '-DDESKTOP', '-D_WIN32_WINNT=0x0A00', '-DNOMINMAX', '-D_FILE_OFFSET_BITS=64', '-include', HERE + '/compat.h', f'-I{HERE}/nx', f'-I{a.work}']
    tag = hashlib.sha1(' '.join(flags).encode()).hexdigest()[:8]

    def compile_one(src):
        obj = f'{a.work}/{os.path.relpath(src, ROOT).replace(os.sep, "_").replace("/", "_")}.{tag}.o'
        dep = obj[:-2] + '.d'
        if os.path.exists(obj) and os.path.exists(dep):
            made = os.path.getmtime(obj)
            needs = open(dep, encoding='utf-8', errors='replace').read().replace('\\\n', ' ').split(': ', 1)[1].split()
            if all(os.path.exists(n) and os.path.getmtime(n) <= made for n in needs):
                return obj, ''
        r = subprocess.run(flags + ['-MMD', '-MF', dep, '-c', src, '-o', obj], capture_output=True, text=True, errors='replace')
        if r.returncode:
            if os.path.exists(obj):
                os.remove(obj)
            return None, f'== {os.path.relpath(src, ROOT)}\n' + r.stderr
        return obj, r.stderr

    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        done = list(ex.map(compile_one, sorted(sources, key=lambda s: -os.path.getsize(s))))
    print(''.join(t for _, t in done), end='')
    if failed := sum(not o for o, _ in done):
        return f'{failed} of {len(sources)} files did not compile'
    version = re.search(r'VERSION "([\d.]+)"', open(ROOT + '/src/version.h', encoding='utf-8').read()).group(1)
    res = a.work + '/program.res.o'  # the icon, the version, and UTF-8 as the way names are written in every call
    subprocess.run(['windres', '-I', HERE, f'-DVERSION=\\"{version}\\"', f'-DVERSION_NUMBERS={version.replace(".", ",")},0', HERE + '/program.rc', '-O', 'coff', '-o', res], check=True)
    exe = a.out + '/cachalote.exe'
    open(a.work + '/objects.txt', 'w').write('\n'.join([o for o, _ in done] + [res]))
    subprocess.run(['g++', '-static', '-Wl,--gc-sections', '-Wl,--wrap=rename,--wrap=remove', '-Wl,--stack,16777216', f'-Wl,-Map,{a.work}/cachalote.map'] + ([] if a.console else ['-mwindows']) + ['-o', a.work + '/cachalote.exe', f'@{a.work}/objects.txt'] + LIBRARIES, check=True)
    subprocess.run(['strip', '-o', exe, a.work + '/cachalote.exe'], check=True)  # (the other one has its names, for addr2line)
    print(f'{exe}: {os.path.getsize(exe) / 1e6:.1f} MB')


if __name__ == '__main__':
    sys.exit(main())
