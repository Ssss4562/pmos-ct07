#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
cpp -nostdinc -I staging/include -I staging/arch/arm64/boot/dts/mediatek -undef -D__DTS__ -x assembler-with-cpp mt6737t-ctyon-ct07.dts | dtc -@ -I dts -O dtb -a 4 -p 4096 -o out/ct07.dtb
