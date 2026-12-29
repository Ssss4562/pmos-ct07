#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")"
if ../phone 'pidof Xorg >/dev/null'; then
    exec ./show
fi
if [[ ${CT07_MODE:-root} == mainline ]]; then
    ../phone 'test "$(hostname)" = ct07-mainline && test ! -e /run/ct07-x'
else
    ../phone 'test -f /etc/ct07-root && test ! -e /run/ct07-x' || {
        echo 'Нужна загрузка CT07 ROOT с рабочим USB SSH и свободным /run/ct07-x.' >&2
        exit 1
    }
fi
[ -f root/usr/libexec/Xorg ] || { echo "Не найдено дерево пакетов xfce/root" >&2; exit 1; }
if [ ! -x ct07-xkeys ] || [ ! -f legacy-access.so ]; then ./build.sh; fi
bash deploy
if [[ ${CT07_MODE:-root} == mainline ]]; then
    ../phone 'cd /run/ct07-x && mkdir -p etc/X11 && cat >etc/X11/xorg.conf' <xorg.conf
fi
tar cf - ct07-xkeys legacy-access.so desktop panel.xml ct07.menu launch | ../phone 'cd /run/ct07-x && tar xf -'
../phone 'sh -s' <prepare
./enable-su
../phone "if [ \"\$(date +%Y)\" -lt 2025 ]; then date -u -s @$(date +%s); fi"
trap './console' ERR
../phone 'sh -s' <start-x
../phone 'sh /run/ct07-x/launch'
for n in {1..10}; do
    if ../phone 'pidof xfdesktop >/dev/null && pidof xfce4-panel >/dev/null && pidof xfwm4 >/dev/null'; then break; fi
    sleep 1
done
./show
