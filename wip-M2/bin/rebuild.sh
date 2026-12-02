#!/bin/bash
cd ~/conker-ws/co3-M2-repo
set -o pipefail
for v in us eu debug ects; do
  if [ $v = us ]; then
    podman exec -w "$PWD" conker-tc bash -c 'python3 tools/toolchain/patch_splat.py >/dev/null; make extract > build-extract.us.log 2>&1 && make -C conker extract >> build-extract.us.log 2>&1 && make -C conker -j4 > build-inner.us.log 2>&1 && make -j4 > build-outer.us.log 2>&1' || { echo FAIL us; exit 1; }
  else
    podman exec -w "$PWD" conker-tc bash -c "make VERSION=$v extract > build-extract.$v.log 2>&1 && make -C conker VERSION=$v extract >> build-extract.$v.log 2>&1 && make -C conker VERSION=$v -j4 > build-inner.$v.log 2>&1 && make -C conker VERSION=$v replace >> build-inner.$v.log 2>&1 && make VERSION=$v -j4 > build-outer.$v.log 2>&1" || { echo FAIL $v; exit 1; }
  fi
  tail -1 build-outer.$v.log
done
