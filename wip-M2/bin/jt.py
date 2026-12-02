#!/usr/bin/env python3
"""jt.py FUNC [OBJ]: print the jump-table targets (offsets from FUNC's start) that the object's .rodata holds for FUNC.
OBJ defaults to ~/conker-ws/ws-co3-M2/idiom/targets/FUNC/od.o (the last od.py build)."""
import sys,subprocess,os,re
func=sys.argv[1]; D=os.path.expanduser(f'~/conker-ws/ws-co3-M2/idiom/targets/{func}')
obj=sys.argv[2] if len(sys.argv)>2 else 'od.o'
def run(c): return subprocess.run(['podman','exec','-w',D,'conker-tc','bash','-c',c],capture_output=True,text=True).stdout
nm=run(f'mips-linux-gnu-nm -n {obj}')
syms=[(int(l.split()[0],16),l.split()[2]) for l in nm.splitlines() if len(l.split())==3 and l.split()[1] in 'Tt']
syms.sort(); st=[a for a,n in syms if n==func][0]; nxt=min([a for a,n in syms if a>st]+[st+0x10000])
rel=[int(l.split()[0],16) for l in run(f'mips-linux-gnu-objdump -r -j .rodata {obj}').splitlines() if 'R_MIPS_32' in l and l.split()[-1]=='.text']
dump=run(f'mips-linux-gnu-objdump -s -j .rodata {obj}')
data={}
for l in dump.splitlines():
    m=re.match(r'^ ([0-9a-f]+) ((?:[0-9a-f]{8} ?){1,4})',l)
    if m:
        a=int(m.group(1),16)
        for k,w in enumerate(m.group(2).split()): data[a+4*k]=int(w,16)
out=[data[r]-st for r in rel if st<=data.get(r,-1)<nxt]
print(' '.join('%x'%x for x in out))
