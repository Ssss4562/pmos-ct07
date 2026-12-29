#!/bin/bash
set -eu
cd "$(dirname "$0")"
mkdir -p out
sed -n '/^#define WIDTH/,/^static void ct07_refresh/{ /^static void ct07_refresh/!p; }' ct07-lcd.c >out/lcd-test.inc
gcc -fsanitize=undefined,bounds -Iout test-panel.c -o out/test-panel
out/test-panel
