#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out
gcc -O2 -fsanitize=undefined,bounds -o out/test-direct kernel/test-direct.c
out/test-direct
gcc -O2 -fsanitize=undefined,bounds -o out/test-keypad boot/test.c
out/test-keypad
python3 - <<'PY'
from pathlib import Path
from boot.image import split_image
import gzip
for mode in ('live', 'boot'):
    name = f'ct07-{mode}64-v3.img'
    base, ram = split_image((Path('images')/name).read_bytes())
    assert b'ssh-ed25519 AAAA' not in gzip.decompress(ram)
    new, ram = split_image((Path('out')/name).read_bytes())
    assert new == base
    assert Path('private/ct07.pub').read_bytes() in gzip.decompress(ram)
    assert b'PRIVATE KEY-----' not in gzip.decompress(ram)
    (Path('out')/f'{mode}.cpio.gz').write_bytes(ram)
PY
export RAMDIR="$PWD/out" CT07_ROOT="$PWD/out/ct07-rootfs-v3.ext4"
e2fsck -fn "$CT07_ROOT"
if [ -n "${QEMU_KERNEL:-}" ]; then
    for mode in live fallback boot; do bash tests/qemu.sh "$mode"; done
fi
