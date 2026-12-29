# The Miyoo's compiler (32-bit ARM), its C library's version (glibc 2.28, from Debian buster), what the decompilation's
# own tools need, an emulator to try the program in, and what opens disc images.
FROM debian:buster-slim AS libc
RUN printf 'deb http://archive.debian.org/debian buster main\n' > /etc/apt/sources.list \
 && apt-get -o Acquire::Check-Valid-Until=false update -qq && apt-get install -y -qq --no-install-recommends libc6-dev-armhf-cross >/dev/null
FROM debian:bookworm-slim
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends make python3 gcc libc6-dev gcc-arm-linux-gnueabihf libc6-dev-armhf-cross curl ca-certificates git qemu-user mame-tools p7zip-full >/dev/null && rm -rf /var/lib/apt/lists/*
RUN mkdir /keep && cp -a /usr/arm-linux-gnueabihf/lib/libgcc_s* /usr/arm-linux-gnueabihf/lib/libatomic* /keep/ && rm -rf /usr/arm-linux-gnueabihf/lib /usr/arm-linux-gnueabihf/include
COPY --from=libc /usr/arm-linux-gnueabihf/lib /usr/arm-linux-gnueabihf/lib
COPY --from=libc /usr/arm-linux-gnueabihf/include /usr/arm-linux-gnueabihf/include
RUN cp -an /keep/. /usr/arm-linux-gnueabihf/lib/
