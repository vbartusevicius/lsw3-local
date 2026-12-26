# Rebuilds keepalive.bin; the result must be identical to the committed file. From the repository root:
#   docker build -t lsw3-keepalive firmware/keepalive
#   docker run --rm -v "$PWD/firmware/keepalive:/w" -w /w lsw3-keepalive sh -c \
#     'arm-none-eabi-as -mcpu=cortex-m4 -mthumb keepalive.S -o /tmp/k.o && arm-none-eabi-objcopy -O binary /tmp/k.o /tmp/k.bin && cmp /tmp/k.bin keepalive.bin && echo identical'
FROM --platform=linux/amd64 debian:bookworm-slim@sha256:89752e4ca018819124905ecbc6990f385c0e2aab3b7cf7ccb104d7ad3fc5ab5b
RUN apt-get update && apt-get install -y --no-install-recommends binutils-arm-none-eabi && rm -rf /var/lib/apt/lists/*
