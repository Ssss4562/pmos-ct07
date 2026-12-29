#!/bin/sh
# Read-only endpoint inventory. Run locally on the phone or pipe into ./phone sh.
# No images, audio, network names or device identifiers are collected.
set -eu
show_nodes() {
    label=$1
    shift
    printf '%-22s' "$label"
    found=0
    for node do
        if [ -e "$node" ]; then
            printf ' %s' "$node"
            found=1
        fi
    done
    if [ "$found" -eq 0 ]; then printf ' -'; fi
    printf '\n'
}
uname -r
printf 'CPU online            '
cat /sys/devices/system/cpu/online
show_nodes 'Display' /dev/fb* /dev/dri/card*
show_nodes 'Input' /dev/input/event*
show_nodes 'USB gadget' /sys/class/udc/*
show_nodes 'USB networking' /sys/class/net/usb* /sys/class/net/rndis*
show_nodes 'Sound cards' /dev/snd/controlC* /proc/asound/card[0-9]*
show_nodes 'PCM playback' /dev/snd/pcm*p
show_nodes 'PCM capture' /dev/snd/pcm*c
show_nodes 'Camera ID probe' /sys/bus/platform/devices/*camera*/sensor_id
show_nodes 'Video and media' /dev/video* /dev/media* /dev/v4l-subdev* /dev/kd_camera_hw*
show_nodes 'Wi-Fi' /sys/class/ieee80211/* /sys/class/net/*/wireless /sys/class/net/wlan*
show_nodes 'CONNSYS' /sys/bus/platform/devices/*consys*/chip_id
show_nodes 'Bluetooth' /sys/class/bluetooth/hci* /dev/stpbt
show_nodes 'Radio and GPS' /dev/radio* /dev/fm /dev/stpgps /dev/gnss*
show_nodes 'Modem' /dev/ccci* /dev/wwan* /dev/cdc-wdm*
show_nodes 'Storage' /sys/block/mmcblk* /sys/class/mmc_host/*
show_nodes 'Power supplies' /sys/class/power_supply/*
show_nodes 'Thermal' /sys/class/thermal/thermal_zone*
show_nodes 'RTC' /dev/rtc*
show_nodes 'LED and backlight' /sys/class/leds/* /sys/class/backlight/*
show_nodes 'Legacy vibrator' /sys/class/timed_output/vibrator /sys/class/leds/vibrator
for f in /sys/class/input/event*/device/name; do
    if [ -f "$f" ]; then printf '%-22s %s\n' "${f%/device/name}" "$(cat "$f")"; fi
done
show_nodes 'I2C buses' /dev/i2c-*
show_nodes 'Watchdog' /dev/watchdog0
for dev in /sys/bus/spi/devices/*; do
    [ -r "$dev/statistics/errors" ] || continue
    printf '%s errors=%s timedout=%s\n' "${dev##*/}" "$(cat "$dev/statistics/errors")" "$(cat "$dev/statistics/timedout")"
done
if [ -r /proc/config.gz ]; then
    zcat /proc/config.gz | grep -E '^(# )?CONFIG_(SOUND|MEDIA_SUPPORT|I2C|BT|WLAN|WIRELESS|RTC_CLASS|THERMAL|POWER_SUPPLY|MMC_MTK|MTK_PMIC_WRAP)[ =]' || :
fi
