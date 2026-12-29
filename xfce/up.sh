#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")"
if ../phone 'pidof Xorg >/dev/null'; then
    exec ./show
fi
../phone 'test -f /etc/ct07-root && test ! -e /run/ct07-x' || {
    echo 'Нужна загрузка CT07 ROOT с рабочим USB SSH и свободным /run/ct07-x.' >&2
    exit 1
}
[ -f root/usr/libexec/Xorg ] || { echo "Не найдено дерево пакетов xfce/root" >&2; exit 1; }
if [ ! -x ct07-xkeys ] || [ ! -f legacy-access.so ]; then ./build.sh; fi
bash deploy
tar cf - ct07-xkeys legacy-access.so desktop panel.xml ct07.menu launch | ../phone 'cd /run/ct07-x && tar xf -'
../phone 'sh -s' <prepare
./enable-su
../phone "if [ \"\$(date +%Y)\" = 2017 ]; then date -u -s @$(date +%s); fi"
trap './console' ERR
../phone 'sh -s' <start-x
../phone 'sh /run/ct07-x/launch'
for n in {1..10}; do
    if ../phone 'pidof xfdesktop >/dev/null && pidof xfce4-panel >/dev/null && pidof xfwm4 >/dev/null'; then break; fi
    sleep 1
done
./show
