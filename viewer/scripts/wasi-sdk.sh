#!/usr/bin/env bash
# Fetches the pinned wasi-sdk (clang + wasm-ld + wasi-libc) into a cache directory outside the repo and
# prints its root on stdout. Used by build-wasm.sh; safe to run on its own.
#
# The release tarball is pinned by version AND sha256. A mismatch aborts before anything is unpacked.
# Cache: $CONKER_WASI_SDK_CACHE, else ${XDG_CACHE_HOME:-$HOME/.cache}/conker-explorer.
set -euo pipefail

WASI_SDK_VERSION=34.0
WASI_SDK_TAG=wasi-sdk-34
case "$(uname -s)-$(uname -m)" in
  Linux-x86_64)  WASI_SDK_PLAT=x86_64-linux; WASI_SDK_SHA256=b761e3a0721dbae9c09a0059e5fdb2bf917d1b4a8a7b430fb3b5aafb0984b2c4 ;;
  Linux-aarch64) WASI_SDK_PLAT=arm64-linux;  WASI_SDK_SHA256=f7e243dff54d60bcc576e94d6166b69f410f2500ae4a9ceef34315be10e77971 ;;
  Darwin-arm64)  WASI_SDK_PLAT=arm64-macos;  WASI_SDK_SHA256=9c59398106b417f8f14913380fdf0097a8cc0ff4af9eb3ce0065a859e88d49e9 ;;
  Darwin-x86_64) WASI_SDK_PLAT=x86_64-macos; WASI_SDK_SHA256=87d27fa8adc68dee59bfbf2e22a6d34ef717c34d6bf1d8af2a56fc929d9ce0eb ;;
  *) echo "wasi-sdk.sh: no pinned wasi-sdk for $(uname -s)-$(uname -m)" >&2; exit 1 ;;
esac

cache="${CONKER_WASI_SDK_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/conker-explorer}"
name="wasi-sdk-${WASI_SDK_VERSION}-${WASI_SDK_PLAT}"
root="$cache/$name"
url="https://github.com/WebAssembly/wasi-sdk/releases/download/${WASI_SDK_TAG}/${name}.tar.gz"

sha256_of() {
  if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1; else shasum -a 256 "$1" | cut -d' ' -f1; fi
}

if [ ! -x "$root/bin/clang" ]; then
  mkdir -p "$cache"
  tmp="$(mktemp -d "$cache/.dl.XXXXXX")"
  trap 'rm -rf "$tmp"' EXIT
  echo "wasi-sdk.sh: downloading $url" >&2
  curl --fail --location --silent --show-error --proto '=https' --tlsv1.2 --retry 3 -o "$tmp/sdk.tar.gz" "$url"
  got="$(sha256_of "$tmp/sdk.tar.gz")"
  if [ "$got" != "$WASI_SDK_SHA256" ]; then
    echo "wasi-sdk.sh: sha256 mismatch for $name.tar.gz: got $got, want $WASI_SDK_SHA256" >&2
    exit 1
  fi
  mkdir "$tmp/x"
  tar -xzf "$tmp/sdk.tar.gz" -C "$tmp/x"
  # Another process may have finished first: keep whichever landed.
  if [ ! -x "$root/bin/clang" ]; then
    rm -rf "$root"
    mv "$tmp/x/$name" "$root"
  fi
  rm -rf "$tmp"
  trap - EXIT
fi
echo "$root"
