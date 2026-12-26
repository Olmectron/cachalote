# What each picture filter asks of the Switch 1's chip: the instructions and the texture reads for each point, as devkitPro's uam makes them.
# From the project's folder: python tools/filtercost.py [FOLDER of more .glsl...]
import re,struct,subprocess,sys,os,glob
D='build/filtercost'
src=open('src/front/filter_texts.h',encoding='utf8').read()
f={m.group(1):m.group(2) for m in re.finditer(r'\{"([\w-]+\.glsl)", R"GLSL\((.*?)\)GLSL"\}',src,re.S)}
for extra in sys.argv[1:]:
    for p in glob.glob(extra+'/*.glsl'): f.setdefault(os.path.basename(p),open(p,encoding='utf8').read())
sh=open('src/gx/shaders.cpp',encoding='utf8').read()
body=sh[sh.index('std::string filter_shader'):]; body=body[:body.index('\n}\n')]
strs=[s.encode().decode('unicode_escape') for s in re.findall(r'"((?:[^"\\]|\\.)*)"',body)]
def text(t):
    i=next(k for k,s in enumerate(strs) if s.startswith('\nvoid main'))
    return ''.join(strs[:i])+t+strs[i]
head='#version 450\nlayout(binding = 8) uniform sampler2D map;\nlayout(binding = 9) uniform sampler2D old;\nlayout(std140, binding = 1) uniform P { vec4 shape; ivec4 modes; };\n#define number modes.x\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n'
os.makedirs(D,exist_ok=True)
for n,t in f.items():
    open(D+'/t.frag','w',encoding='utf8').write(head+text(t))
    r=subprocess.run(['C:/devkitPro/tools/bin/uam.exe','-s','frag','--raw='+D+'/t.bin',D+'/t.frag'],capture_output=True,text=True)
    if r.returncode: print(n,'refused',(r.stdout+r.stderr)[:200]); continue
    b=open(D+'/t.bin','rb').read()
    w=struct.unpack('<%dQ'%(len(b)//8),b[:len(b)//8*8])
    ops=[];tex=0;back=0
    # code is in groups of four words, the first says how they're scheduled
    start=0
    for i,x in enumerate(w):
        if (i-start)%4==0: continue
        top=x>>48
        if x==0x50b0000000070f00: continue
        if top>>8 in (0xd8,0xda,0xc0,0xdc,0xde,0xdd,0xd9,0xdf): tex+=1
        if top>>4==0xe24:
            off=(x>>20)&0xffffff; off-= (off>>23)<<24
            back+=off<0 and off!=-8 and off!=-16
        ops.append(x)
    # the line that best goes through what a console measured of eleven of them docked, 1920x1080 at 768 MHz (Toronja Loader, 2026-12-26; within 0.8 ms):
    # the instructions and then the reads, less what the picture takes without a filter. In the hands, 1280x720 at 307 MHz, it's a ninth more.
    # At most: one that leaves early where there's nothing to do takes far less (Smooth edges a third, Sharper a half)
    k=len(ops); ms=max(0,k/98+tex/4.1-0.8)
    print('%-22s %4d instructions %3d reads %d loops  handheld %.1f ms, docked %.1f'%(n,k,tex,back,ms*2.5/2.25,ms))
