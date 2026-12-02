#!/usr/bin/env python3
"""sweep.py BASE.c VARIANTS.py: each variant = (name, old, new); writes v/<name>.c and prints the asmdiff score."""
import sys, subprocess, os, re
base = open(sys.argv[1]).read()
ns = {}; exec(open(sys.argv[2]).read(), ns)
env = dict(os.environ, CONKER_WS=os.path.expanduser('~/conker-ws/ws-co3-M2'))
R = os.path.expanduser('~/conker-ws/co3-M2-repo')
obj, fn = ns['OBJ'], ns['FUNC']
for name, *pairs in ns['VARIANTS']:
    s = base
    ok = True
    for old, new in pairs:
        if old not in s: print(name, 'MISSING', old[:40]); ok = False; break
        s = s.replace(old, new, 1)
    if not ok: continue
    p = os.path.expanduser('~/conker-ws/ws-co3-M2/ms/v/%s.c' % name); open(p, 'w').write(s)
    r = subprocess.run(['python3', 'tools/idiom/idiom.py', 'target', obj, fn, p, '--version', 'debug'], cwd=R, env=env, capture_output=True, text=True)
    if r.returncode: print(name, 'TARGET-FAIL', (r.stdout + r.stderr)[-300:]); continue
    r = subprocess.run(['python3', 'tools/idiom/idiom.py', 'asmdiff', fn, '/nonexistent.c'], cwd=R, env=env, capture_output=True, text=True)
    print(name, (r.stdout + r.stderr).splitlines()[0] if (r.stdout + r.stderr) else '?')
