#!/usr/bin/env python3
"""datacmp.py OBJ.o SECTION ROMOFF [SKIP]: compare an object's section (relocated words masked) with the debug ROM image."""
import sys,subprocess,struct
o,sec,off=sys.argv[1],sys.argv[2],int(sys.argv[3],16)
W='/home/ethan/conker-ws/ws-co3-M2'
subprocess.run(['podman','exec','-w',W,'conker-tc','bash','-c',f'mips-linux-gnu-objcopy -O binary -j {sec} {o} /tmp/f5sec.bin; cp /tmp/f5sec.bin {W}/sec.bin; mips-linux-gnu-readelf -r {o} > {W}/sec.rel'],check=True)
d=open(W+'/sec.bin','rb').read()
rel=set(); cur=None
for l in open(W+'/sec.rel'):
    if l.startswith('Relocation section'): cur=l.split("'")[1]
    elif cur=='.rel'+sec and l[:8].strip() and l[0] in '0123456789abcdef':
        rel.add(int(l.split()[0],16))
rom=open('/home/ethan/conker-ws/co3-M2-repo/conker/conker.debug.bin','rb').read()[off:off+len(d)]
print('size 0x%X, relocs %d'%(len(d),len(rel)))
bad=0
for i in range(0,len(d),4):
    if i in rel: continue
    if d[i:i+4]!=rom[i:i+4]:
        print('  +0x%X: obj %s rom %s'%(i,d[i:i+4].hex(),rom[i:i+4].hex())); bad+=1
        if bad>12: break
print('first diffs:',bad)
