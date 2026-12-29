#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
root=${MTKOSS:-../../../mtk-oss}
g="$root/components/gnss/src"
mkdir -p ../out
# Interrupt the 3.18 GPS driver's blocking read on shutdown.
sed -e 's/signal(SIGTERM, on_signal);/struct sigaction act = { .sa_handler = on_signal }; sigemptyset(\&act.sa_mask); sigaction(SIGTERM, \&act, NULL);/' \
    -e '/pthread_join(rx, NULL);/i\    pthread_kill(rx, SIGTERM);' \
    "$g/mnld/mnld_main.c" >../out/mnld_main.c
aarch64-linux-gnu-gcc -static -pthread -std=gnu11 -D_GNU_SOURCE -Os -s \
    -I"$root/common/config" -I"$root/platform/mt6735-k3.18" -I"$g" -I"$g/mnld" \
    "$root/common/config/mtkoss_config.c" "$g"/{chip_stream,ephemeris,gnss_fix,pvt,sha256}.c \
    ../out/mnld_main.c "$g"/mnld/mnld_{chip,frames,hal,nmea}.c -lm -o ../out/mnld
sed -e 's@/data/@/run/ct07-gnss/data/@g' -e 's@/system/lib/libmnl.so@/run/ct07-gnss/libmnl.so@g' \
    -e 's@^log.file = .*@log.file = /run/ct07-gnss/mnld.log@' "$root/devices/ctyon-ct07/gnss/gnss.conf" >../out/gnss.conf
