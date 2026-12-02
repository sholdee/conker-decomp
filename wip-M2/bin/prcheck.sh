#!/bin/bash
# full pre-PR check list (after a clean build of all four ROMs by rebuild.sh with clean)
R=~/conker-ws/co3-M2-repo; M=~/conker-ws/co3-M2-master
cd $R
git -C $R worktree list | grep -q co3-M2-master || git -C $R worktree add -f $M origin/integration >/dev/null 2>&1
git -C $M checkout -q --detach origin/integration
echo "== accounting us"; python3 tools/accounting.py --tsv $HOME/conker-ws/ws-co3-M2/scratch/acc.tsv | tail -2; diff -q tools/accounting.tsv $HOME/conker-ws/ws-co3-M2/scratch/acc.tsv && echo manifest-same
python3 tools/manifest_cmp.py tools/accounting.tsv $HOME/conker-ws/ws-co3-M2/scratch/acc.tsv 2>&1 | tail -1
git ls-tree -r -z --full-tree HEAD -- conker/src conker/include > $HOME/conker-ws/ws-co3-M2/scratch/committed.txt
for v in eu debug ects; do echo "== accounting $v"; python3 tools/accounting.py --version $v --base $M/conker --committed $HOME/conker-ws/ws-co3-M2/scratch/committed.txt 2>&1 | tail -2; done
echo "== listcheck"; python3 tools/listcheck.py $M/conker conker 2>&1 | tail -5
echo "== devicecheck"; python3 tools/devicecheck.py conker tools/devices_max.txt --base $M/tools/devices_max.txt 2>&1 | tail -3
for v in us eu debug; do echo "== linkcheck $v"; python3 tools/linkcheck.py $R/conker --version $v 2>&1 | tail -3; done
echo "== assetids"; python3 tools/assetids.py --check 2>&1 | tail -1
echo "== warncheck"; python3 tools/warncheck.py build-inner.us.log tools/warnings_max.txt conker 2>&1 | tail -1
for v in eu debug ects; do python3 tools/warncheck.py build-inner.$v.log tools/warnings_max.$v.txt --us-log build-inner.us.log 2>&1 | tail -1; done
echo "== viewer gen --check"; (cd viewer && node scripts/gen.ts --check 2>&1 | tail -2)
echo "== listcheck --bodies"; python3 tools/listcheck.py --bodies conker 2>&1 | tail -3
echo "== tool tests"; for t in tools/test_*.py; do printf '%s: ' $t; python3 -I -B $t 2>&1 | tail -1; done
echo "== viewer tsc + vitest"; (cd viewer && node scripts/gen.ts --uncommitted 2>&1 | tail -1; npx tsc --noEmit -p . 2>&1 | tail -2; npx vitest run 2>&1 | tail -4)
