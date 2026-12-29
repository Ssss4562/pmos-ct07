#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
if [[ ! -s staging/Makefile ]]; then
    if [[ ! -e staging.tar.gz ]]; then
        curl -fL --retry 2 -o staging.tar.gz "https://gitlab.com/api/v4/projects/38618062/repository/archive.tar.gz?sha=$(cat revision)"
    fi
    sha256sum -c staging.sha256
    mkdir -p staging
    tar -xf staging.tar.gz -C staging --strip-components=1
fi
./install-drivers.sh
cp ct07.config out/.config
./make.sh olddefconfig
for option in FB_CT07 MFD_SYSCON MEDIATEK_WATCHDOG PSTORE_RAM USB_MUSB_MEDIATEK MTK_PMIC_WRAP MFD_MT6397 REGULATOR_MT6328 RTC_CLASS POWER_SUPPLY INPUT_REGULATOR_HAPTIC COMMON_CLK_MT6735_IMGSYS I2C_MT65XX CFG80211 SND_PCM CRYPTO_LIB_SHA256 TUN; do
    grep -qx "CONFIG_${option}=y" out/.config
done
./dt.sh
./make.sh Image
./build-ssh.sh
./test-panel.sh
python3 pack.py
python3 validate.py --image
(cd dist && sha256sum ct07-mainline-live.img >SHA256SUMS)
