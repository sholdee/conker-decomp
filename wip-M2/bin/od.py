#!/usr/bin/env python3
"""od.py OBJECT FUNC FILE [N]: build FILE (debug) through idiom.py target, objdump FUNC from it and from target.o,
print the number of differing rows and the first N diff rows (own scorer for functions the idiom locator fails on)."""
import sys,subprocess,os,re,difflib
obj,func,src=sys.argv[1:4]; N=int(sys.argv[4]) if len(sys.argv)>4 else 0
WS=os.path.expanduser('~/conker-ws/ws-co3-M2'); REPO=os.path.expanduser('~/conker-ws/co3-M2-repo')
env=dict(os.environ,CONKER_WS=WS)
r=subprocess.run(['python3','tools/idiom/idiom.py','target',obj,func,src,'--version',os.environ.get('V','debug')],cwd=REPO,env=env,capture_output=True,text=True)
D=f'{WS}/idiom/targets/{func}'
if r.returncode: print('TARGET-FAIL',r.stdout[-300:],r.stderr[-300:]); sys.exit(1)
stub=[x for x in os.environ.get('STUB','').split(',') if x]
if stub:
    t=open(D+'/base.c').read()
    for nm in stub:
        m=re.search(r'^[A-Za-z_][\w \*]*\b'+nm+r'\([^;{]*\)\s*\{',t,flags=re.M)
        if not m: print('STUB-NOT-FOUND',nm); continue
        i=m.end(); d=1
        while d:
            c=t[i]; d+= (c=='{') - (c=='}'); i+=1
        t=t[:m.end()]+'}'+t[i:]
    open(D+'/base.c','w').write(t)
r=subprocess.run(['podman','exec','-w',D,'conker-tc','bash','-c','bash compile.sh base.c -o od.o >/dev/null 2>od.err; mips-linux-gnu-objdump -dr od.o > od.dis; mips-linux-gnu-objdump -dr target.o > od.tgt'],capture_output=True,text=True)
def fn(path,name):
    out=[];on=False;st=0
    for l in open(path):
        m=re.match(r'^([0-9a-f]+) <(.*)>:$',l)
        if m: on=(m.group(2)==name); st=int(m.group(1),16); continue
        if not on: continue
        m=re.match(r'^\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+(.*)$',l)
        if m:
            t=re.sub(r'\s+',' ',m.group(2)).strip()
            t=re.sub(r'<[^>]*>','',t)
            t=re.sub(r'^(b\w*) (.*?)([0-9a-f]+) ?$',lambda k:k.group(1)+' '+k.group(2)+'@%x'%(int(k.group(3),16)-st),t) if re.match(r'^b',t) else t
            out.append(t)
        elif 'R_MIPS' in l and out:
            m2=re.search(r'R_MIPS_(\w+)\s+(\S+)',l)
            if m2 and m2.group(1) in('26',): out[-1]+=' '+m2.group(2)
    return out
a=fn(D+'/od.tgt',func); b=fn(D+'/od.dis',func)
if not b: print('BUILD-FAIL', open(D+'/od.err').read()[-400:]); sys.exit(1)
sm=difflib.SequenceMatcher(None,a,b,autojunk=False)
rows=[];nd=0
for tag,i1,i2,j1,j2 in sm.get_opcodes():
    if tag=='equal': continue
    n=max(i2-i1,j2-j1); nd+=n
    for k in range(n):
        l=a[i1+k] if i1+k<i2 else ''; rr=b[j1+k] if j1+k<j2 else ''
        rows.append(f'{i1+k:4d} {l:38s} | {rr}')
print(f'diff rows {nd}; target {len(a)} form {len(b)}')
for x in rows[:N]: print(x)
