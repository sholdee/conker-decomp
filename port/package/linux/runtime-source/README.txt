The source of the AppImage runtime
==================================

This archive belongs to the AppImage with the same version number. It holds the source of the program at the start of
that file, the AppImage runtime. The runtime contains the library libfuse, which has the GNU Lesser General Public
License, version 2.1. With this archive you can change libfuse and build the runtime again. The license texts are in
the source archives and in the folder usr/share/licenses/sloprano64 of the AppImage.

- fuse-3.15.0.tar.xz: libfuse, as its project publishes it
- type2-runtime-20251108.tar.gz: the runtime, as the AppImage project publishes it. Its file
  patches/libfuse/mount.c.diff is the only change to libfuse.
- squashfuse-0.5.2.tar.gz: squashfuse, as its project publishes it
- extracted-folder.patch: the change of the Sloprano 64 authors to the runtime, under the license of the runtime
- SHA256SUMS: the SHA-256 of the three source archives
- RUNTIME-SHA256: the SHA-256 of the runtime in the AppImage, which this build made
- Containerfile: the tools of the build. build.sh: the steps of the build.

Build the runtime again
-----------------------
You need podman or docker. Run these commands in the folder of this file:

  podman build -t runtime-tools -f Containerfile .
  mkdir out
  podman run --rm --network none -v "$PWD:/source:ro" -v "$PWD/out:/out" runtime-tools sh /source/build.sh /out

The first command gets the tools from the network. The build itself needs no network. The result is
out/runtime-x86_64. Without a change it has the SHA-256 in RUNTIME-SHA256, if Alpine Linux still has the same packages.
If your system uses SELinux, add --security-opt label=disable after "run".

To change libfuse, unpack it here (tar -xf fuse-3.15.0.tar.xz), change the files in the folder fuse-3.15.0, and run the
last command again. build.sh adds the patch of the AppImage project itself.

Put your runtime into the AppImage
----------------------------------
In these commands, old.AppImage is the file that you have:

  offset=$(./old.AppImage --appimage-offset)
  tail -c +$((offset + 1)) old.AppImage | cat out/runtime-x86_64 - > new.AppImage
  chmod +x new.AppImage
