#!/bin/bash
# IPv4 via the PC. No host routing changes, root privileges or listening port.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
cc -Wall -O2 usb-net.c -o out/usb-net $(pkg-config --cflags --libs slirp)
aarch64-linux-gnu-gcc -Wall -Os -s -static -DCT07_TAP usb-net.c -o out/ct07tap
./phone 'set -eu
test "$(hostname)" = ct07-mainline
test -c /dev/net/tun
test ! -d /sys/class/net/ct07tap
! ip route | grep -q "^default "
umask 077
cat >/run/ct07tap && chmod 700 /run/ct07tap' <out/ct07tap
exec out/usb-net ./phone 'set -eu
mkdir /run/net-ct07
cd /run/net-ct07
restore() {
    for f in /etc/resolv.conf /run/ct07-x/etc/resolv.conf; do
        [ -f "$f" ] && grep -qx "nameserver 10.77.0.3" "$f" || continue
        name=$(echo "$f" | tr / _)
        if [ -f "$name" ]; then cat "$name" >"$f"; else rm -f "$f"; fi
    done
    cd /run
    rm -rf /run/net-ct07
}
trap restore EXIT
trap "exit 1" TERM INT HUP
exec 3<&0
/run/ct07tap <&3 3<&- &
pid=$!
for n in $(seq 1 50); do
    test ! -d /sys/class/net/ct07tap || break
    sleep 0.1
done
ip addr add 10.77.0.15/24 dev ct07tap
ip link set ct07tap up
ip route add default via 10.77.0.2 dev ct07tap
for f in /etc/resolv.conf /run/ct07-x/etc/resolv.conf; do
    [ -d "${f%/*}" ] || continue
    [ ! -f "$f" ] || cp -L "$f" "$(echo "$f" | tr / _)"
    echo "nameserver 10.77.0.3" >"$f"
done
echo "CT07 IPv4 over USB ready" >&2
wait "$pid"'
