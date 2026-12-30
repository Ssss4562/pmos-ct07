#!/bin/bash
# Build the aarch64 desktop on a Linux host with Alpine apk-tools 3.
set -euo pipefail
cd "$(dirname "$0")"
work=${CT07_SDK:-$PWD/../out/arm64}
export CT07_SDK=$work
apk=${APK:-apk}
mkdir -p "$work/sdk" "$work/root/etc/apk" "$work/root/var/cache/apk"
test -d /usr/include/X11
keys=${ALPINE_KEYS:-/etc/apk/keys}
test -d "$keys" || { echo "Set ALPINE_KEYS to a trusted Alpine apk key directory" >&2; exit 1; }
cp -a "$keys" "$work/root/etc/apk/"
printf '%s\n' https://cdn.alpinelinux.org/alpine/v3.22/{main,community} >"$work/root/etc/apk/repositories"
cmd=("$apk" --root "$work/root" --arch aarch64)
mapfile -t packages <"${CT07_PACKAGES:-packages}"
"${cmd[@]}" --usermode --initdb --no-scripts add "${packages[@]}"
chmod u+r "$work/root/bin/bbsuid"
"${cmd[@]}" fetch --output "$work/sdk" linux-headers musl-dev
for a in "$work"/sdk/*.apk; do tar -C "$work/sdk" -xf "$a" --warning=no-unknown-keyword; done
ln -sfn /usr/include/X11 "$work/sdk/usr/include/X11"
./compile.sh
