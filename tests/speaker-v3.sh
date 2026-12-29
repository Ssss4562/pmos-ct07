#!/bin/sh
# Run on CT07 v3 with alsa-utils. Takes stereo 48 kHz S32_LE on stdin.
set -eu
[ "$(uname -r)" = 3.18.140 ] && [ -f /etc/ct07-root ] || exit 1
grep -q '^00-08: I2S0DL1_PLayback ' /proc/asound/pcm || exit 1
cd /run
mkdir ct07-speaker.lock || exit 1
get() { amixer -c 0 cget "name=$1" | sed -n 's/^  : values=//p'; }
set_ctl() { amixer -q -c 0 cset "name=$1" "$2" </dev/null; }
restore() {
    set +e
    if [ -n "${active:-}" ]; then
        set_ctl Ext_Speaker_Amp_Switch Off
        set_ctl Audio_Amp_L_Switch Off
        set_ctl Audio_Amp_R_Switch Off
        set_ctl Headset_PGAL_GAIN "$left"
        set_ctl Headset_PGAR_GAIN "$right"
        set_ctl Audio_I2S0dl1_hd_Switch "$hd"
    fi
    rmdir ct07-speaker.lock
}
trap restore EXIT
trap 'exit 1' INT TERM HUP
for ctl in Audio_Amp_L_Switch Audio_Amp_R_Switch Ext_Speaker_Amp_Switch; do
    [ "$(get "$ctl")" = 0 ] || exit 1
done
left=$(get Headset_PGAL_GAIN)
right=$(get Headset_PGAR_GAIN)
hd=$(get Audio_I2S0dl1_hd_Switch)
[ -n "$left" ] && [ -n "$right" ] && [ -n "$hd" ] || exit 1
active=1
set_ctl Audio_I2S0dl1_hd_Switch On
set_ctl Headset_PGAR_GAIN 18
set_ctl Headset_PGAL_GAIN 18
set_ctl Audio_Amp_R_Switch On
set_ctl Audio_Amp_L_Switch On
set_ctl Ext_Speaker_Amp_Switch On
aplay -D hw:0,8 -t raw -c 2 -r 48000 -f S32_LE --period-size=2048 --buffer-size=4096
