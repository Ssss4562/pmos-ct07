#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
git clone --branch ct07-go-arm64 --single-branch https://github.com/nomorecoolnicknames/android_kernel_ctyon_ct07.git src
git -C src checkout --detach "$(cat commit64)"
git -C src apply "$PWD/ct07-64.patch"
git -C src apply "$PWD/ct07-pcm-rw.patch"
cp .config src/.config
cp cust.dtsi src/arch/arm64/boot/dts/
make -C src olddefconfig
make -C src -j"${JOBS:-4}" Image
