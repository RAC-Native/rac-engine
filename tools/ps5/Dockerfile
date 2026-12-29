# The Linux machine that builds the PS5's programs (ps5_setup.py): build.sh's needs, then those of the Vulkan driver's build
FROM ubuntu:26.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        ca-certificates curl wget git python3 pkg-config make gcc g++ libc6-dev cmake ninja-build glslc unzip xz-utils rsync patch bsdextrautils \
        clang-18 lld-18 llvm-18 \
        meson bison flex glslang-tools python3-mako python3-yaml python3-packaging llvm-18-dev libclang-18-dev libclang-cpp18-dev \
        libclc-18-dev libllvmspirvlib-18-dev spirv-tools spirv-tools-dev zlib1g-dev libzstd-dev libelf-dev libdrm-dev libexpat1-dev \
    && rm -rf /var/lib/apt/lists/*
ENV PATH=/usr/lib/llvm-18/bin:$PATH LLVM_CONFIG=/usr/lib/llvm-18/bin/llvm-config
