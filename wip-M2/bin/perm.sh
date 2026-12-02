#!/bin/bash
# perm.sh DIR SECONDS : run decomp-permuter (-j3, stack diffs) in the container; container PID in DIR/pid
D=$1; S=${2:-1800}
cd ~/conker-ws/co3-M2-repo
podman exec -w "$PWD" conker-tc bash -c "echo \$\$ > $D/pid; exec timeout -s INT $S python3 tools/decomp-permuter/permuter.py $D --stack-diffs -j6" > $D/perm.log 2>&1
echo "permuter done: $D"; ls $D | grep -c output-; ls $D | grep output- | sort -t- -k2 -n | head -3
