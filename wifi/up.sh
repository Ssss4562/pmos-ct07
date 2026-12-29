#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")"
if ../phone 'test -f /etc/ct07-root && wpa_cli -i wlan0 status 2>/dev/null | grep -q "^wpa_state=COMPLETED$" && ip -4 addr show wlan0 | grep -q "inet "'; then
    ../phone 'wpa_cli -i wlan0 status | grep -E "^(ssid|ip_address|wpa_state)="'
    exit 0
fi
../phone 'test -f /etc/ct07-root && mkdir -p /run/ct07-wifi && chmod 700 /run/ct07-wifi'
if ! ../phone 'test -s /run/ct07-wifi/wifi.conf'; then
    (cd fw && sha256sum -c ../firmware.sha256)
    test -x launcher && test -x wmt_loader || { echo "Install the extras archive first"; exit 1; }
    IFS= read -r -p 'SSID: ' ssid
    [[ -n "$ssid" && "$ssid" != *'"'* && "$ssid" != *'\'* ]] || exit 2
    IFS= read -r -s -p 'WPA2 passphrase: ' pass
    echo
    printf '%s\n%s\n' "$ssid" "$pass" | ../phone '
        set -eu
        umask 077
        cd /run/ct07-wifi
        IFS= read -r ssid
        IFS= read -r pass
        config=$(printf "%s\n" "$pass" | wpa_passphrase "$ssid")
        echo ctrl_interface=/run/wpa_supplicant >wifi.new
        printf "%s\n" "$config" | grep -v "#psk=" >>wifi.new
        mv wifi.new wifi.conf'
    unset pass
fi
if ! ../phone 'test -c /dev/wmtWifi && pidof launcher >/dev/null'; then
    tar cf - launcher wmt_loader fw | ../phone 'cd /run/ct07-wifi && tar xf -'
    ../phone 'sh -s' <start
fi
../phone 'sh -s' <<'SH'
set -eu
cd /run/ct07-wifi
if [ ! -e /sys/class/net/wlan0 ]; then printf 1 >/dev/wmtWifi; fi
for n in $(seq 1 10); do [ ! -e /sys/class/net/wlan0 ] || break; sleep 1; done
ip link set wlan0 up
if ! pidof wpa_supplicant >/dev/null; then
    mkdir -p /run/wpa_supplicant
    setsid wpa_supplicant -i wlan0 -D nl80211 -c /run/ct07-wifi/wifi.conf >wpa.log 2>&1 </dev/null &
fi
for n in $(seq 1 30); do
    wpa_cli -i wlan0 status 2>/dev/null | grep -q '^wpa_state=COMPLETED$' && break
    sleep 1
done
wpa_cli -i wlan0 status | grep -q '^wpa_state=COMPLETED$' || { tail wpa.log; exit 1; }
if [ ! -e resolv.before ] && [ -f /etc/resolv.conf ]; then cp -L /etc/resolv.conf resolv.before; fi
if ! ip -4 addr show wlan0 | grep -q 'inet '; then
    udhcpc -i wlan0 -p /run/ct07-wifi/dhcp.pid -n -t 4
fi
if [ -d /run/ct07-x/etc ]; then cp -L /etc/resolv.conf /run/ct07-x/etc/resolv.conf; fi
wpa_cli -i wlan0 status | grep -E '^(ssid|ip_address|wpa_state)='
SH
