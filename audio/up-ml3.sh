#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export CT07_MODE=mainline
../phone 'test "$(uname -r)" = 7.3.0-rc3-ct07-ml3 && test ! -e /dev/mmcblk0 &&
    test -d /run/ct07-x/home/ct07 && grep -q "CT07" /proc/asound/cards'
if ! ../phone 'test -x /run/ct07-x/usr/bin/arecord'; then
    ../xfce/pkg add alsa-utils
fi
../phone 'set -eu
cd /run/ct07-x
test ! -L etc/asound.conf
if [ -e etc/asound.conf ]; then grep -q "^# CT07 ML3" etc/asound.conf; fi
cat >etc/asound.conf
for node in /dev/snd/controlC0 /dev/snd/pcmC0D0p /dev/snd/pcmC0D0c; do
    test -c "$node"
    chgrp 10000 "$node"
    chmod 660 "$node"
done' <<'CONF'
# CT07 ML3 speaker and microphone
pcm.!default {
    type plug
    slave {
        pcm "hw:CT07,0"
        rate 48000
        channels 2
        format S16_LE
    }
    route_policy copy
}
CONF
