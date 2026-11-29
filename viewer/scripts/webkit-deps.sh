#!/usr/bin/env bash
# Playwright's WebKit build for Linux targets Ubuntu 24.04. On another distribution (Fedora, Arch, ...) it misses
# two Ubuntu libraries: ICU 74 and libjpeg 8 (it bundles the rest). This script fetches them, without root, from
# the Ubuntu archive into ~/.cache/conker-explorer/webkit-deps/lib, pinned by SHA-256. scripts/e2e.ts preloads
# them when it starts WebKit. Nothing is installed system-wide.
#   bash scripts/webkit-deps.sh
set -euo pipefail
dest=${CONKER_WEBKIT_DEPS:-$HOME/.cache/conker-explorer/webkit-deps}
mirror=${UBUNTU_MIRROR:-http://archive.ubuntu.com/ubuntu}
debs=(
  "pool/main/i/icu/libicu74_74.2-1ubuntu3_amd64.deb d29c97a21a3e3254731cfac186e4d4e611e5e67d2c9a0430f6acfbd9acaefa2e"
  "pool/main/libj/libjpeg-turbo/libjpeg-turbo8_2.1.5-2ubuntu2_amd64.deb f68b5b23bc8a1688fb787d2aed7e2cdf895a73022f6a5025e183162dac4500b2"
)
if [ "$(uname -m)" != x86_64 ]; then
  echo "webkit-deps: only x86_64 is pinned" >&2
  exit 1
fi
mkdir -p "$dest/dl" "$dest/lib"
for entry in "${debs[@]}"; do
  path=${entry% *}
  sum=${entry#* }
  file=$dest/dl/$(basename "$path")
  if [ ! -f "$file" ]; then
    curl -sSfL -o "$file.part" "$mirror/$path"
    mv "$file.part" "$file"
  fi
  if ! echo "$sum  $file" | sha256sum -c --quiet; then
    rm -f "$file"
    echo "webkit-deps: checksum mismatch for $file" >&2
    exit 1
  fi
  x=$(mktemp -d)
  (cd "$x" && ar x "$file" && tar xf data.tar.*)
  cp -a "$x"/usr/lib/x86_64-linux-gnu/lib*.so.* "$dest/lib/"
  rm -rf "$x"
done
echo "webkit-deps: libraries in $dest/lib"
