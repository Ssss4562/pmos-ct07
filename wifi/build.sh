#!/bin/bash
set -e
cd "$(dirname "$0")"
sed "/^    if (chown(CONNECTIVITY_PROC_WMT_DBG/,/ALOGI(\"chown wmt_tm/d" ../../mtk-oss/components/connectivity/src/wmt_loader.c >wmt_loader.c
for f in wmt_loader launcher;do
src=../../mtk-oss/components/connectivity/src/$f.c; if [ "$f" = wmt_loader ];then src=wmt_loader.c;fi
../../gcc*aarch*/bin/aarch64-linux-gnu-gcc -D_GNU_SOURCE -std=gnu99 -static -pthread -Os -s -I. -I../../mtk-oss/platform/mt6735-k3.18 "$src" -o "$f"
done
