#!/bin/bash
# Install only on v3 ROOT. Does not resize partitions or filesystems.
set -euo pipefail
cd "$(dirname "$0")"
case "$*" in ""|--wifi) ;; *) echo "Usage: $0 [--wifi]" >&2; exit 2 ;; esac
work=${CT07_SDK:-$PWD/../out/arm64}
test -x "$work/ct07-xkeys" && test -x "$work/ct07-fit"
test "$(cat "$work/root/etc/apk/arch")" = aarch64
size=$(du -sk "$work/root" | awk '{print $1}')
../phone "sh -s -- $size $*" <preflight
tar --owner=0 --group=0 -cf - -C "$work/root" . -C "$work" ct07-fit ct07-xkeys legacy-access.so |
    gzip -1 | ../phone 'cd /opt/ct07-x64 && tar xzf -'
../phone 'sh -se' <../arm64/prepare
../arm64/upload.sh
# Use a private, per-installation password, never a shared preset.
sed 's@/run/ct07-x@/opt/ct07-x64@g; /^cd /d' ../xfce/enable-su | bash
../phone 'sh -se' <activate
