#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
../phone 'test -f /etc/ct07-root && test "$(uname -r)" = 3.18.140 &&
    test -d /run/ct07-x/home/ct07 && grep -q "^00-08: I2S0DL1_PLayback " /proc/asound/pcm'
if ! ../phone 'test -x /run/ct07-x/usr/bin/aplay'; then
    ../xfce/pkg add alsa-utils
fi
../phone 'set -eu
cd /run/ct07-x
test ! -L etc/asound.conf
if [ -e etc/asound.conf ]; then
    grep -q "^# CT07 v3 external speaker" etc/asound.conf || exit 1
fi
cat >etc/asound.conf
for node in /dev/snd/controlC0 /dev/snd/pcmC0D8p /dev/snd/pcmC0D1c; do
    test -c "$node"
    chgrp 10000 "$node"
    chmod 660 "$node"
done' <asound.conf
