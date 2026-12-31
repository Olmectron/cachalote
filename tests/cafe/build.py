# The Wii U's test program: python build.py [folder to leave it in]. It needs devkitPro with devkitPPC and wut
import os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
kit = os.environ.get('KIT', 'C:/devkitPro' if os.name == 'nt' else '/opt/devkitpro')
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, 'out')
env = dict(os.environ, DEVKITPRO=kit)
x = '.exe' if os.name == 'nt' else ''
gcc, gxx, tools = f'{kit}/devkitPPC/bin/powerpc-eabi-gcc{x}', f'{kit}/devkitPPC/bin/powerpc-eabi-g++{x}', f'{kit}/tools/bin/'
wut = f'{kit}/wut'
flags = ['-DESPRESSO', '-mcpu=750', '-meabi', '-mhard-float', '-D__WIIU__', '-D__WUT__', '-O2', '-g0', '-ffunction-sections', f'-I{wut}/include', '-w']
def do(*a):
    r = subprocess.run(a, env=env, capture_output=True, text=True)
    if r.returncode: sys.exit('\n'.join(x for x in (r.stdout + r.stderr).splitlines() if 'error' in x or 'undefined' in x)[:5000] or r.stderr)
for d in ('code', 'content/a folder', 'meta', 'o'): os.makedirs(f'{out}/{d}', exist_ok=True)
o = out + '/o/'
do(gcc, *flags, '-std=gnu11', '-c', here + '/main.c', '-o', o + 'main.o')
do(gxx, *flags, '-std=gnu++20', '-fno-exceptions', '-fno-rtti', '-c', here + '/acts.cpp', '-o', o + 'acts.o')
do(gxx, *flags, f'-specs={wut}/share/wut.specs', o + 'main.o', o + 'acts.o', f'-L{wut}/lib', '-lwut', '-lm', '-o', o + 'test.elf')
do(tools + 'elf2rpl' + x, o + 'test.elf', out + '/code/test.rpx')
do(gcc, *flags, '-std=gnu11', '-c', here + '/helper.c', '-o', o + 'helper.o')
# (its own function is where it begins: the kit's start for libraries doesn't come back)
do(tools + 'rplexportgen' + x, here + '/helper.def', o + 'exports.s')
do(gcc, *flags, '-x', 'assembler-with-cpp', '-c', o + 'exports.s', '-o', o + 'exports.o')
do(gcc, *flags, f'-specs={wut}/share/wut.specs', '-Wl,--entry=rpl_entry', o + 'helper.o', o + 'exports.o', f'-L{wut}/lib', '-lwut', '-o', o + 'helper.elf')
do(tools + 'elf2rpl' + x, '--rpl', o + 'helper.elf', out + '/code/helper.rpl')
def text(name, s): open(f'{out}/{name}', 'w', newline='').write(s)
text('content/some.txt', 'abcdefghijklmnopqrstuvwxyz')
text('content/a folder/other.txt', 'other')
text('code/cos.xml', '<?xml version="1.0" encoding="utf-8"?>\n<app type="complex" access="777">\n  <argstr type="string" length="4096">test.rpx</argstr>\n</app>\n')
text('code/app.xml', '<?xml version="1.0" encoding="utf-8"?>\n<app type="complex" access="777">\n  <title_id type="hexBinary" length="8">0005000010ABCDEF</title_id>\n</app>\n')
text('meta/meta.xml', '<?xml version="1.0" encoding="utf-8"?>\n<menu type="complex" access="777">\n  <region type="hexBinary" length="4">00000007</region>\n  <shortname_en type="string" length="256">A test</shortname_en>\n</menu>\n')
print('made:', os.path.getsize(out + '/code/test.rpx'), os.path.getsize(out + '/code/helper.rpl'))
