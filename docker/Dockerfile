# Build image for GoldHEN plugins (FPFCMode, CustomMaps).
# Mirrors the GoldHEN Plugins SDK / Plugins Repository CI: Ubuntu + system LLVM,
# illusion0001's (now illusionyy) OpenOrbis toolchain build, GoldHEN SDK static lib.
#
#   docker build -t ps4-goldhen-build docker/
#   MSYS_NO_PATHCONV=1 docker run --rm -v "D:/Siggi/Desktop/Projects/BeatSaberMods/PS4:/work" \
#       -w /work/FPFCMode ps4-goldhen-build make

FROM ubuntu:24.04

ARG OO_TOOLCHAIN_TAG=0.0.1.560-66f503f
ARG GOLDHEN_SDK_COMMIT=bcea3c7ef01dac6d7f9f49ebf9e90fe66d86f5f7

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        clang lld llvm make git curl ca-certificates xz-utils file && \
    rm -rf /var/lib/apt/lists/*

# OpenOrbis toolchain (extracts to OpenOrbis/PS4Toolchain, as in GoldHEN CI).
ENV OO_PS4_TOOLCHAIN=/opt/OpenOrbis/PS4Toolchain
RUN mkdir -p /opt && \
    curl -fsSL "https://github.com/illusionyy/OpenOrbis-PS4-Toolchain/releases/download/${OO_TOOLCHAIN_TAG}/toolchain.tar.gz" \
      | tar xz -C /opt && \
    test -x "$OO_PS4_TOOLCHAIN/bin/linux/create-fself"

# GoldHEN Plugins SDK: builds build/crtprx.o + libGoldHEN_Hook.a (plugins link both
# from $GOLDHEN_SDK) and installs headers/lib into the toolchain.
ENV GOLDHEN_SDK=/opt/GoldHEN_Plugins_SDK
RUN git clone https://github.com/GoldHEN/GoldHEN_Plugins_SDK.git "$GOLDHEN_SDK" && \
    git -C "$GOLDHEN_SDK" checkout --quiet "$GOLDHEN_SDK_COMMIT" && \
    make -C "$GOLDHEN_SDK" install && \
    test -f "$GOLDHEN_SDK/build/crtprx.o" && test -f "$GOLDHEN_SDK/libGoldHEN_Hook.a"

ENV PATH=$OO_PS4_TOOLCHAIN/bin/linux:$PATH
LABEL org.opencontainers.image.description="OpenOrbis ${OO_TOOLCHAIN_TAG} + GoldHEN_Plugins_SDK ${GOLDHEN_SDK_COMMIT}"
WORKDIR /work
