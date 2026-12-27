# The loader image of the release build (port/package/release/loader.sh): the pinned Ubuntu 22.04 base of the
# release image and targets.sh, with GTK 3 from the same dated Ubuntu snapshot. The C library, the C++ library and
# zlib stay the base image's own. GTK 3 is the one host library of abi.tsv that the base lacks. libconker-gpu.so
# needs it, so without it the loader cannot bind the library's symbols.
FROM docker.io/library/ubuntu:22.04@sha256:9040fa528ca1bf83869d9572c53fa2047335e980ac5606774b369d3363d97591
ENV DEBIAN_FRONTEND=noninteractive
ARG SNAPSHOT=20261215T000000Z
# The snapshot is served over HTTPS only, so ca-certificates comes first from a live mirror, as in the release image.
RUN sed -i 's#http://\(archive\|security\)\.ubuntu\.com#http://azure.archive.ubuntu.com#g' /etc/apt/sources.list \
 && apt-get update && apt-get install -y --no-install-recommends ca-certificates && rm -rf /var/lib/apt/lists/* \
 && sed -i "s#http://azure.archive.ubuntu.com/ubuntu/#https://snapshot.ubuntu.com/ubuntu/${SNAPSHOT}/#g" /etc/apt/sources.list
RUN printf 'Acquire::Retries "8";\nAcquire::https::Timeout "180";\nAcquire::Queue-Mode "access";\n' \
      > /etc/apt/apt.conf.d/80-retries
RUN apt-get update && apt-get install -y --no-install-recommends libgtk-3-0=3.24.33-1ubuntu2.2 \
 && rm -rf /var/lib/apt/lists/* \
 && dpkg-query -W libc6 libstdc++6 libgcc-s1 zlib1g libgtk-3-0 > /loader-packages.txt
