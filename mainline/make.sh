#!/bin/bash
set -eu
cd "$(dirname "$0")"
export KBUILD_BUILD_USER=ct07 KBUILD_BUILD_HOST=mainline
exec make -C staging O="$PWD/out" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j4 "$@"
