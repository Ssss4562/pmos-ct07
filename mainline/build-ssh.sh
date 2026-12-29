#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
cd out
v=2026.95
if ! test -s dropbear.tar.bz2; then
    curl -fSL --retry 2 "https://matt.ucc.asn.au/dropbear/releases/dropbear-$v.tar.bz2" -o dropbear.tar.bz2
fi
echo '931b8ed5e8f5493951af656bf0e52164e7cc49a073f8942fabb580472680ad36  dropbear.tar.bz2' |sha256sum -c -
tar xf dropbear.tar.bz2
cd "dropbear-$v"
cat >localoptions.h <<'HEADER'
#define DROPBEAR_SVR_PASSWORD_AUTH 0
#define DROPBEAR_SVR_PAM_AUTH 0
#define DROPBEAR_SVR_PUBKEY_AUTH 1
HEADER
CFLAGS="-Os -march=armv8-a -fno-strict-aliasing" ./configure --host=aarch64-linux-gnu --enable-static --disable-zlib --disable-utmp --disable-utmpx --disable-wtmp --disable-wtmpx --disable-lastlog --disable-loginfunc --disable-shadow --enable-bundled-libtom
make -j5 PROGRAMS=dropbear
aarch64-linux-gnu-strip -o ../dropbear64 dropbear
file ../dropbear64 |grep 'ARM aarch64.*statically linked'
