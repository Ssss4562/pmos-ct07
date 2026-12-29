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
mfd=staging/drivers/mfd
soc=staging/drivers/soc/mediatek
cp ct07-meter.c "$mfd/"
cp ct07-consys.c "$soc/"
grep -q ct07-meter "$mfd/Makefile" || echo 'obj-$(CONFIG_REGULATOR_MT6328) += ct07-meter.o' >>"$mfd/Makefile"
grep -q ct07-consys "$soc/Makefile" || echo 'obj-$(CONFIG_ARCH_MEDIATEK) += ct07-consys.o' >>"$soc/Makefile"
if ! grep -q ct07-meter "$mfd/mt6397-core.c"; then
    sed -i '/^static const struct mfd_cell mt6328_devs\[\] = {/a\	{ .name = "ct07-meter" },' "$mfd/mt6397-core.c"
fi
# MT6735 reset bits are sparse. The MCU reset is bit 12, distinct from CONN bit 9.
wdt=staging/include/dt-bindings/reset/mediatek,mt6735-wdt.h
if ! grep -q MT6735_TOPRGU_CONN_MCU_RST "$wdt"; then
    sed -i '/^#define MT6735_TOPRGU_RST_NUM/c\#define MT6735_TOPRGU_CONN_MCU_RST 12\n#define MT6735_TOPRGU_RST_NUM 16' "$wdt"
fi
grep -q 'ct07-meter' "$mfd/mt6397-core.c"
grep -q MT6735_TOPRGU_CONN_MCU_RST "$wdt"
cp ct07-camera.c "$soc/"
grep -q ct07-camera "$soc/Makefile" || echo 'obj-$(CONFIG_COMMON_CLK_MT6735_IMGSYS) += ct07-camera.o' >>"$soc/Makefile"
cp ct07-audio.c staging/sound/
grep -q ct07-audio staging/sound/Makefile || echo 'obj-$(CONFIG_SND_PCM) += ct07-audio.o' >>staging/sound/Makefile
