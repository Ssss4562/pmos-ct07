#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
umask 077
test -s out/owner.cpio.gz
./phone 'set -e
test "$(hostname)" = ct07-mainline
test ! -e /dev/mmcblk0
grep -q "^40000000-400fffff : reserved" /proc/iomem
test "$(cat /sys/class/graphics/fb0/virtual_size)" = 240,320
test "$(cat /sys/class/graphics/fb0/stride)" = 1024
grep -q "grabbed /dev/input/event" /run/keypad.log
grep -q configured /sys/class/udc/*/state
for n in errors timedout; do test "$(cat /sys/bus/spi/devices/spi0.0/statistics/$n)" = 0; done
uname -r; uptime
cat /run/keypad.log
cat /sys/bus/spi/devices/spi0.0/statistics/bytes_tx
'
python3 - <<'PY' | ./phone 'sha256sum -c -'
import gzip, hashlib, stat
from pathlib import Path
data=gzip.decompress(Path('out/owner.cpio.gz').read_bytes())
off=0
while True:
    header=data[off:off+110]
    assert header[:6]==b'070701'
    mode,size,nlen=[int(header[i:i+8],16) for i in (14,54,94)]
    name=data[off+110:off+109+nlen].decode()
    if name=='TRAILER!!!':
        break
    start=(off+110+nlen+3)&~3
    if stat.S_ISREG(mode):
        print(hashlib.sha256(data[start:start+size]).hexdigest(), ' /'+name)
    off=(start+size+3)&~3
PY
echo "Live files and devices OK"
