#!/bin/bash
# Non-streaming probe. Keep the WLAN MCU in reset. No NVRAM or RF access.
set -euo pipefail
cd "$(dirname "$0")"
fw=WIFI_RAM_CODE_6735
src=${1:-../wifi/fw/$fw}
expected=$(awk -v file="$fw" '$2==file { print $1 }' ../wifi/firmware.sha256)
[[ -n "$expected" && $(sha256sum <"$src" | cut -d' ' -f1) = "$expected" ]] || {
    echo 'Unexpected CT07 WLAN firmware' >&2
    exit 1
}
./phone 'set -eu
test "$(hostname)" = ct07-mainline
test "$(uname -r)" = 7.3.0-rc3-ct07-ml3
cd /sys/bus/platform/devices/18070000.consys
cat chip_id
mkdir -p /lib/firmware
file=/lib/firmware/WIFI_RAM_CODE_6735
if [ ! -e "$file" ]; then
    trap "rm -f $file" EXIT
    cat >"$file"
else
    cat >/dev/null
fi
test "$(sha256sum <"$file" | cut -d" " -f1)" = '"$expected"'
test "$(cat firmware_sections)" = 4
echo "4 sections parsed, MCU held in reset"
cat power/runtime_status' <"$src"
