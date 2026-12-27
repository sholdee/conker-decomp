#!/bin/sh
# Build the AppImage runtime from the source archives beside this file, without network, in the image of Containerfile:
#
#     sh build.sh OUT
#
# OUT gets runtime-x86_64 (the program at the start of the AppImage), runtime-x86_64.debug (its symbols), runtime.map
# (its link map) and packages.txt (the packages of the image). A folder with a name in place of an archive also works:
# unpack libfuse to fuse-3.15.0 beside this file, change it, and the build takes the folder.
#
# This is the type 2 runtime of the AppImage project (github.com/AppImage/type2-runtime, tag 20251108) without
# Zstandard: squashfuse and the runtime use zlib only.
#
# The steps, versions and the patch of libfuse are those of that tag (scripts/docker/Dockerfile,
# scripts/common/install-dependencies.sh, scripts/build-runtime.sh and src/runtime/Makefile). The differences:
# - libfuse without its tools and examples: installing the tools makes a device file, which a rootless build cannot do,
# - squashfuse with zlib only, and no -lzstd,
# - extracted-folder.patch: the runtime deletes the folder that --appimage-extract-and-run unpacks, and only one start
#   at a time unpacks into it.
set -eu
here=$(cd -- "$(dirname -- "$0")" && pwd)
out=$(cd -- "$1" && pwd)
rm -rf /build
mkdir /build
cd /build
for name in type2-runtime-20251108 fuse-3.15.0 squashfuse-0.5.2; do
    if [ -d "$here/$name" ]; then
        cp -r "$here/$name" .
    else
        tar -xf "$here/$name".tar.*
    fi
done
(cd fuse-3.15.0 && patch -p1 < ../type2-runtime-20251108/patches/libfuse/mount.c.diff \
 && mkdir build && cd build && meson setup --prefix=/usr -Dutils=false -Dexamples=false .. \
 && meson configure --default-library static \
 && ninja install)
(cd squashfuse-0.5.2 && export CFLAGS="-ffunction-sections -fdata-sections -Os" && ./autogen.sh \
 && ./configure --without-zstd --without-xz --without-lzo --without-lz4 LDFLAGS="-static" \
 && make -j4 && make install && install -m 644 ./*.h /usr/local/include/squashfuse)
cd type2-runtime-20251108
patch -p1 < "$here/extracted-folder.patch"
cd src/runtime
make CC=clang-19 GIT_COMMIT=20251108-without-zstd \
    LIBS="-lsquashfuse -lsquashfuse_ll -lz -lfuse3 -lmimalloc -Wl,-Map=/build/runtime.map" runtime
objcopy --only-keep-debug runtime "$out/runtime-x86_64.debug"
strip --strip-debug --strip-unneeded runtime
cp runtime "$out/runtime-x86_64"
printf 'AI\002' | dd of="$out/runtime-x86_64" bs=1 count=3 seek=8 conv=notrunc
cp /build/runtime.map /packages.txt "$out/"
