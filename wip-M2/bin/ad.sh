#!/bin/bash
# ad.sh OBJECT FUNC FILE [lines] : retarget and print asmdiff score (+ first N rows)
cd ~/conker-ws/co3-M2-repo
export CONKER_WS=~/conker-ws/ws-co3-M2
python3 tools/idiom/idiom.py target "$1" "$2" "$3" --version ${V:-debug} >/dev/null 2>&1 || { echo TARGET-FAIL; python3 tools/idiom/idiom.py target "$1" "$2" "$3" --version ${V:-debug} 2>&1 | tail -5; exit 1; }
python3 tools/idiom/idiom.py asmdiff "$2" /nonexistent.c 2>&1 | head -${4:-1}
