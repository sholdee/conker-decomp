#!/usr/bin/env bash
# The port's changes of RT64: one patch for each topic, patches/NN-topic.patch, applied in the order of the numbers.
#   patches.sh list       prints the patches in this order.
#   patches.sh key        prints the key of the patched source: a changed patch, pin or image gives a new source folder.
#   patches.sh apply SRC  applies them to the RT64 source tree SRC. It stops at the first patch that does not apply.
# build.sh, build-windows.sh and package/release/build.sh use it. A wrong name or an empty folder is an error.
set -euo pipefail
export LC_ALL=C  # the order of the names must not depend on the language of the computer
src=${2:+$(realpath -- "$2")}
cd -- "$(dirname -- "$0")"
fail() { echo "port/rt64/patches.sh: $*" >&2; exit 1; }

[[ ! -e rt64.patch ]] || fail "rt64.patch is there again. Its changes belong into patches/ (port/rt64/README.md, \"The patches\")"
shopt -s nullglob dotglob
patches=(patches/*)
(( ${#patches[@]} )) || fail "no patch in patches/"
last=
for patch in "${patches[@]}"; do
    [[ $patch =~ ^patches/([0-9][0-9])-[a-z0-9-]+\.patch$ && -s $patch ]] || fail "$patch is no patch with a name like 07-stall-log.patch"
    [[ ${BASH_REMATCH[1]} != "$last" ]] || fail "two patches have the number $last"
    last=${BASH_REMATCH[1]}
done

case "${1:-}" in
list) printf '%s\n' "${patches[@]}" ;;
key) sha256sum build.sh patches.sh "${patches[@]}" plume-stencil.patch Containerfile | sha256sum | cut -c1-16 ;;
apply)
    # In a folder of another repository, git apply skips each file and still reports success.
    [[ -n $src && $(git -C "$src" rev-parse --show-toplevel 2>/dev/null) == "$src" ]] ||
        fail "apply needs the RT64 source tree, the top folder of a git repository"
    for patch in "${patches[@]}"; do
        git -C "$src" apply "$PWD/$patch" || fail "$patch does not apply"
    done
    # 19-own-shaders.patch adds ConkerTextureSampler.hlsli in place of this file, whose texture filter comes from a forum
    # post without a license. A patch that deletes the file would quote the filter.
    rm -f -- "$src/src/shaders/TextureSampler.hlsli" ;;
*) fail "use list, key or apply SRC" ;;
esac
