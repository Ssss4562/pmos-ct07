#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
kernel=${1:-out/owner.Image}
hostkey=private/qemu-$(date +%s)
qemu-system-aarch64 -machine virt -cpu cortex-a53 -m 448 -smp 1 -nographic -no-reboot \
-netdev user,id=n,restrict=on,net=172.16.42.0/24,host=172.16.42.254,dhcpstart=172.16.42.10,hostfwd=tcp:127.0.0.1:32430-172.16.42.1:22 -device virtio-net-device,netdev=n -device virtio-rng-device \
-kernel "$kernel" -initrd out/owner.cpio.gz -append "console=ttyAMA0 rdinit=/init ct07.test=virt loglevel=6" >out/qemu.log 2>&1 </dev/null &
pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT
for n in {1..100}; do
    kill -0 "$pid" || { tail -25 out/qemu.log; exit 1; }
    if grep -Fq 'RAM userspace ready' out/qemu.log && timeout 3 ssh-keyscan -p 32430 -t ed25519 127.0.0.1 >"$hostkey" 2>/dev/null && [ -s "$hostkey" ]; then
        ssh -F /dev/null -p 32430 -i private/ct07 -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=8 -o StrictHostKeyChecking=yes -o "UserKnownHostsFile=$hostkey" root@127.0.0.1 'set -e; uname -a; id; pidof ct07-keypad; cat /run/usb.log /run/ssh.log |head -4; test ! -f /etc/ct07-root; free -m; cat /proc/cmdline'
        exit 0
    fi
    sleep 1
done
tail -25 out/qemu.log
exit 1
