#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
work=${CT07_SDK:-$PWD/../out/arm64}
root=$work/root
sdk=$work/sdk
cc=(aarch64-linux-gnu-gcc -std=gnu99 -march=armv8-a -Os -Wall -nostdlib -nostdinc -isystem "$sdk/usr/include")
"${cc[@]}" -fPIC -shared -o "$work/legacy-access.so" ../xfce/legacy-access.c pcm-legacy.c "$root/lib/libc.musl-aarch64.so.1"
for pair in 'ct07-xkeys ../xfce/xkeys.c' 'ct07-fit fit.c'; do
    read -r name src <<<"$pair"
    "${cc[@]}" -Wl,--dynamic-linker=/lib/ld-musl-aarch64.so.1 -Wl,--allow-shlib-undefined -o "$work/$name" "$sdk"/usr/lib/{crt1,crti}.o "$src" "$root"/usr/lib/{libXtst,libX11}.so.6 "$root/lib/libc.musl-aarch64.so.1" "$sdk/usr/lib/crtn.o" -lgcc
done
