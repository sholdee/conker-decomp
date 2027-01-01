#!/bin/bash
# refresh_model.sh: builds and runs refresh_model.cpp, the model of a display that does not run at a whole number of Hz.
# No graphics card, about ten seconds.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=$(cd "$here/../../../.." && pwd)/port/build/refresh-model
mkdir -p "$out"
${CXX:-c++} -std=c++20 -O2 -Wall "$here/refresh_model.cpp" -o "$out/model"
"$out/model"
