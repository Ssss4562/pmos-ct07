#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
phone=${CT07_PHONE:-../phone}
tar --owner=0 --group=0 -cf - battery desktop launch gtk.css fastfetch.jsonc fastfetch-small.jsonc user.js userChrome.css panel.xml layout -C ../xfce xorg.conf ct07.menu -C ../audio asound.conf | "$phone" 'cd /opt/ct07-x64 && tar xf - && sh layout'
cd ../autostart
tar --owner=0 --group=0 -cf - start network ct07-desktop.start -C ../xfce start-x switch | "$phone" 'cd /opt/ct07-desktop.new && tar xf -'
"$phone" 'cat >/opt/ct07-desktop.new/wmt-start' <../wifi/start
"$phone" "echo $(date +%s) >/opt/ct07-desktop.new/epoch"
