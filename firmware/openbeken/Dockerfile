# Toolchain for building OpenBeken for the RDA5981 (LSW-3).
# linux/amd64 because the prebuilt sdk/OpenRDA5981/ota_lzma/xz is an x86-64 ELF.
# Arm GCC 6-2017-q2-update is what upstream CI uses for OpenRDA5981.
FROM --platform=linux/amd64 debian:bookworm-slim@sha256:89752e4ca018819124905ecbc6990f385c0e2aab3b7cf7ccb104d7ad3fc5ab5b

ARG GCC_URL=https://armkeil.blob.core.windows.net/developer/Files/downloads/gnu-rm/6-2017q2/gcc-arm-none-eabi-6-2017-q2-update-linux.tar.bz2
ARG GCC_SHA256=e68e4b2fe348ecb567c27985355dff75b65319a0f6595d44a18a8c5e05887cc3
ARG GCC_DIR=gcc-arm-none-eabi-6-2017-q2-update

RUN apt-get update && apt-get install -y --no-install-recommends \
        make python3 git curl ca-certificates bzip2 \
    && rm -rf /var/lib/apt/lists/*

RUN set -eux; \
    curl -fL -o /tmp/gcc.tar.bz2 "$GCC_URL"; \
    echo "$GCC_SHA256  /tmp/gcc.tar.bz2" | sha256sum -c -; \
    tar -C /opt -xjf /tmp/gcc.tar.bz2; \
    rm /tmp/gcc.tar.bz2; \
    test -x /opt/$GCC_DIR/bin/arm-none-eabi-gcc; \
    /opt/$GCC_DIR/bin/arm-none-eabi-gcc --version | head -1

ENV ARM_NONE_EABI_GCC_PATH=/opt/gcc-arm-none-eabi-6-2017-q2-update
ENV PATH=/opt/gcc-arm-none-eabi-6-2017-q2-update/bin:$PATH

WORKDIR /repo
