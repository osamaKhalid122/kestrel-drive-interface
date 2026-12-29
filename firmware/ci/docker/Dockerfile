# Kestrel Drive Interface (KDI-1) - WP8 CI image
#
# Pins exactly the toolchain versions installed on the development box
# (Debian 13 "trixie", amd64), recorded with --version on 2026-12-28:
#   arm-none-eabi-gcc 14.2.1  (gcc-arm-none-eabi 15:14.2.rel1-1)
#   gcc               14.2.0  (gcc 4:14.2.0-1, gcc-14 14.2.0-19)
#   cppcheck          2.17.1  (cppcheck 2.17.1-2, MISRA addon misra.py)
#   clang-tidy        19.1.7  (clang-tidy-19 1:19.1.7-3+b1)
#   gcovr             7.2     (gcovr 7.2+really-1.1)
#   cmake             3.31.6  (cmake 3.31.6-2)
#   ninja             1.12.1  (ninja-build 1.12.1-1)
#   ripgrep           14.1.1  (ripgrep 14.1.1-1+b4)
#   flock             util-linux 2.41.5 (util-linux 2.41.5-0+deb13u1)
#
# Base image pinned by digest: the multi-arch index digest of debian:trixie-slim,
# read from the public Docker Hub registry API (Docker-Content-Digest) on 2026-12-28.
# Debian package versions are only guaranteed while the trixie archive (or snapshot)
# still serves them.
# libnewlib-arm-none-eabi is installed explicitly and pinned. It is only a
# Recommends of gcc-arm-none-eabi, so --no-install-recommends leaves it out.
# Without it, arm-none-eabi-gcc cannot find newlib headers such as string.h.
# Unity 2.7.0 is vendored inside each WP tree (tests/unity), so it is not
# installed here. CMock is not used by any WP yet (Phase B decision).
FROM debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979

ENV DEBIAN_FRONTEND=noninteractive \
    LC_ALL=C.UTF-8

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      gcc=4:14.2.0-1 \
      gcc-14=14.2.0-19 \
      gcc-arm-none-eabi=15:14.2.rel1-1 \
      libnewlib-arm-none-eabi=4.5.0.20241231-1 \
      binutils-arm-none-eabi=2.44-3+23+b1 \
      cppcheck=2.17.1-2 \
      clang-tidy-19=1:19.1.7-3+b1 \
      clang-tidy=1:19.0-63 \
      gcovr=7.2+really-1.1 \
      cmake=3.31.6-2 \
      ninja-build=1.12.1-1 \
      ripgrep=14.1.1-1+b4 \
      util-linux=2.41.5-0+deb13u1 \
      python3=3.13.5-1 \
      make=4.4.1-2 \
      bash=5.2.37-2+b10 \
      coreutils=9.7-3 \
      findutils=4.10.0-3 \
      sed=4.9-2+deb13u1 \
      grep=3.11-4 \
 && rm -rf /var/lib/apt/lists/*

# Fail the image build if any pinned tool reports an unexpected version.
RUN set -eu; \
    arm-none-eabi-gcc --version | head -n1 | grep -F '14.2.1' ; \
    test -f /usr/lib/arm-none-eabi/include/string.h ; \
    gcc --version | head -n1 | grep -F '14.2.0' ; \
    cppcheck --version | grep -F 'Cppcheck 2.17.1' ; \
    test -f /usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py ; \
    clang-tidy --version | grep -F '19.1.7' ; \
    gcovr --version | head -n1 | grep -F 'gcovr 7.2' ; \
    cmake --version | head -n1 | grep -F 'cmake version 3.31.6' ; \
    ninja --version | grep -Fx '1.12.1' ; \
    rg --version | head -n1 | grep -F 'ripgrep 14.1.1' ; \
    flock --version | grep -F 'util-linux 2.41.5'

# Non-root user (WP8-14). The workspace is bind-mounted; CI passes the runner uid
# with --user if the mount is not writable by uid 1000.
RUN useradd --create-home --uid 1000 ci
USER ci

WORKDIR /work
CMD ["bash"]
