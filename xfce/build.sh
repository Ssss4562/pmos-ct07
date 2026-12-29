#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")"
if [ ! -f sdk/usr/lib/crt1.o ]; then
    mkdir -p sdk/usr/include
    ln -sfn /usr/include/X11 sdk/usr/include/X11
    ./apk fetch --output sdk musl-dev linux-headers
    for a in sdk/*.apk; do tar -C sdk -xzf "$a" --warning=no-unknown-keyword; done
fi
cc=(../../gcc-linaro-*_arm-linux-gnueabi/bin/arm-linux-gnueabi-gcc -std=gnu99 -march=armv7-a -mfloat-abi=hard -mfpu=vfpv3-d16 -Os -Wall -Wextra -nostdlib -nostdinc -isystem sdk/usr/include)
"${cc[@]}" -fPIC -shared -o legacy-access.so legacy-access.c root/lib/libc.musl-armv7.so.1
if [ -f xkeys.c ]; then
    "${cc[@]}" -Wl,--dynamic-linker=/lib/ld-musl-armhf.so.1 -Wl,--allow-shlib-undefined -o ct07-xkeys sdk/usr/lib/{crt1,crti}.o xkeys.c root/usr/lib/{libXtst,libX11}.so.6 root/lib/libc.musl-armv7.so.1 sdk/usr/lib/crtn.o -lgcc
fi
