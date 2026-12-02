#!/usr/bin/env python3
"""jtcheck.py OBJ: exit 1 unless blood_spawnFatalHit's jump table in OBJ sends each case where the ROM's
jtbl_debug_8007DA64 does (offsets from the function start), and the out-of-range branch (beqz at after
sltiu at,...,20) goes where the ROM's does (0x1E8, the default gore call)."""
import sys,subprocess,re
WANT='ec 1e8 178 10c 198 12c 12c ec 1b8 1b8 200 200 1e8 1e8 200 150 b4 d4 200 200'
obj=sys.argv[1]; func='blood_spawnFatalHit'
run=lambda c: subprocess.run(c,shell=True,capture_output=True,text=True).stdout
nm=run(f'mips-linux-gnu-nm -n {obj}')
syms=sorted((int(l.split()[0],16),l.split()[2]) for l in nm.splitlines() if len(l.split())==3 and l.split()[1] in 'Tt')
st=[a for a,n in syms if n==func][0]; nxt=min([a for a,n in syms if a>st]+[st+0x10000])
rel=[int(l.split()[0],16) for l in run(f'mips-linux-gnu-objdump -r -j .rodata {obj}').splitlines() if 'R_MIPS_32' in l and l.split()[-1]=='.text']
data={}
for l in run(f'mips-linux-gnu-objdump -s -j .rodata {obj}').splitlines():
    m=re.match(r'^ ([0-9a-f]+) ((?:[0-9a-f]{8} ?){1,4})',l)
    if m:
        a=int(m.group(1),16)
        for k,w in enumerate(m.group(2).split()): data[a+4*k]=int(w,16)
got=' '.join('%x'%(data[r]-st) for r in rel if st<=data.get(r,-1)<nxt)
if got!=WANT: sys.exit(1)
dis=run(f'mips-linux-gnu-objdump -d --start-address={st} --stop-address={nxt} {obj}').splitlines()
seen=False
for l in dis:
    if re.search(r'\tsltiu\tat,\w+,20$',l): seen=True; continue
    m=re.search(r'\tbeqz\tat,([0-9a-f]+)',l)
    if seen and m: sys.exit(0 if int(m.group(1),16)-st==0x1e8 else 1)
sys.exit(1)
