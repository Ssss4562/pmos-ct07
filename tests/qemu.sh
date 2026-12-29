#!/bin/bash
set -eu
cd "$(dirname "$0")"
kernel=${QEMU_KERNEL:?Set QEMU_KERNEL to an ARM64 virt kernel}
args=()
case $1 in
    live) initrd=${RAMDIR:-.}/live.cpio.gz; expected='RAM userspace ready';;
    fallback) initrd=${RAMDIR:-.}/boot.cpio.gz; expected='Root unavailable: RAM mode';;
    boot)
        initrd=${RAMDIR:-.}/boot.cpio.gz
        expected='OpenRC finished'
        overlay=$(mktemp "$PWD/check.XXXXXX")
        trap 'rm -f "$overlay"' EXIT
        qemu-img create -q -f qcow2 -F raw -b "${CT07_ROOT:-$PWD/ct07-rootfs-v3.ext4}" "$overlay"
        args=(-drive file="$overlay",format=qcow2,if=none,id=r -device virtio-blk-device,drive=r);;
    *) exit 2;;
esac
log="${RAMDIR:-.}/$1-test.log"
qemu-system-aarch64 -machine virt -cpu cortex-a53 -m 512 -smp 2 -nographic -no-reboot \
    -netdev user,id=n,restrict=on -device virtio-net-device,netdev=n -device virtio-rng-device \
    -kernel "$kernel" -initrd "$initrd" -append "console=ttyAMA0 rdinit=/init ct07.test=virt loglevel=5" \
    "${args[@]}" >"$log" 2>&1 &
pid=$!
trap 'kill "$pid" 2>/dev/null || true; wait "$pid" || true; if [ -n "${overlay:-}" ]; then rm -f "$overlay"; fi' EXIT
for i in {1..120}; do
    if grep -Fq "$expected" "$log" && grep -q 'SSH-2.0-dropbear' "$log" &&
       grep -q '/usr/bin/ct07-keypad' "$log"; then
        if [ "$1" = boot ]; then grep -q 'Starting local .*ok' "$log"; else grep -q '/bin/sh -i' "$log"; fi
        echo "$1 OK"
        exit 0
    fi
    kill -0 "$pid" 2>/dev/null || break
    sleep 1
done
cat "$log"
exit 1
