#!/bin/bash
set -eu
cd "$(dirname "$0")"
fb=staging/drivers/video/fbdev
kp=staging/drivers/input/keyboard
cp ct07-lcd.c "$fb/"
cp ct07-kpd.c "$kp/"
if ! grep -q '^config FB_CT07' "$fb/Kconfig"; then
    cat >>"$fb/Kconfig" <<'KCONFIG'

config FB_CT07
	bool "CT07 SPI console with LK handoff"
	depends on ARCH_MEDIATEK && FB=y && SPI=y && GPIOLIB
	select FB_SYSMEM_HELPERS
	default y
KCONFIG
fi
grep -q ct07-lcd "$fb/Makefile" || echo 'obj-$(CONFIG_FB_CT07) += ct07-lcd.o' >>"$fb/Makefile"
grep -q ct07-kpd "$kp/Makefile" || echo 'obj-$(CONFIG_ARCH_MEDIATEK) += ct07-kpd.o' >>"$kp/Makefile"
serial=staging/drivers/tty/serial
cp ct07-log.c "$serial/"
grep -q ct07-log "$serial/Makefile" || echo 'obj-$(CONFIG_ARCH_MEDIATEK) += ct07-log.o' >>"$serial/Makefile"
