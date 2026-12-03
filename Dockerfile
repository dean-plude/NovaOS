FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y \
    ca-certificates \
    git \
    cmake \
    make \
    ninja-build \
    nasm \
    python3 \
    clang \
    lld \
    llvm \
    libc++-dev \
    gcc-mingw-w64-x86-64 \
    mtools \
    dosfstools \
    xorriso \
    p7zip-full \
    dosbox \
    ccache \
    && rm -rf /var/lib/apt/lists/*

ENV PATH="/usr/lib/ccache:${PATH}"
ENV CCACHE_DIR=/root/.ccache
ENV CCACHE_MAXSIZE=30G
ENV CCACHE_COMPRESS=true

WORKDIR /src

CMD ["bash", "scripts/build.sh"]
