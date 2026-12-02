#!/bin/bash
# qstart.sh NAME DIR SECONDS: wait until "M2 NAME" heads ~/conker-ws/.fleet/permq.txt and fewer than LIMIT (default 3) runs are on
# the machine; then, holding ~/conker-ws/.fleet/perm.lock, remove the line and start perm.sh (the lock is held until
# the run's processes are up). Then waits for the run to end.
NAME=$1; D=$2; S=$3; Q=~/conker-ws/.fleet/permq.txt
# run dirs: the fleet's shared count (one line per run)
runs() { bash ~/conker-ws/.fleet/permcount.sh | wc -l; }
while true; do
  started=$(
    exec 9>~/conker-ws/.fleet/perm.lock; flock 9
    if [ "$(head -1 $Q)" = "M2 $NAME" ] && [ "$(runs)" -lt ${LIMIT:-3} ]; then
      sed -i "1{/^M2 $NAME\$/d}" $Q
      nohup bash ~/conker-ws/ws-co3-M2/bin/perm.sh "$D" "$S" > "$D.qstart.log" 2>&1 9>&- &
      for i in $(seq 30); do sleep 1; pgrep -f "[p]ermuter.py $D" >/dev/null && break; done
      echo yes
    fi
  )
  [ "$started" = yes ] && break
  sleep 30
done
date; echo "started $NAME"
sleep 10
while pgrep -f "[p]ermuter.py $D" >/dev/null; do sleep 30; done
date; echo "ended $NAME"; ls $D | grep ^output | sort -t- -k2 -n | head -3
