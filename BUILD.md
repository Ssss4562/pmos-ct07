# Исходники и тесты

В основе релиза лежит [дерево ядра CT07](https://github.com/nomorecoolnicknames/android_kernel_ctyon_ct07/tree/02a53177cc0ce7bd115fdc1b61b3bcada5a21e5c) с патчами kernel/ct07-64.patch и kernel/ct07-pcm-rw.patch. Второй патч отключает неисправный mmap на PCM 0,1 и 0,8. В kernel/ лежат конфигурация, сгенерированный cust.dtsi, исходник цикла вывода для тестирования и лицензия Linux. Патч переносит регистрацию SPI, добавляет ожидание готовности панели, прямой вывод RGB565 из framebuffer и диагностику загрузки.

Сборка ядра использует GCC Linaro 4.9.4 2017.01 aarch64-linux-gnu. Для статической клавиатуры нужен arm-linux-gnueabi-gcc той же версии. Обе программы должны быть доступны в PATH. Подготовьте images/ по инструкции из README.

```sh
./kernel/build.sh
mkdir -p out
arm-linux-gnueabi-gcc -static -Os -Wall -s boot/keypad.c -o out/ct07-keypad
python3 boot/image.py images/ct07-live64-v3.img out/rebuilt.img \
  --kernel kernel/src/arch/arm64/boot/Image --keypad out/ct07-keypad
```

Для сборки тестового образа v3 ROOT с исправлением PCM используйте публичный шаблон v3.0.0-rc.1 и собранное выше ядро.

```sh
python3 boot/image.py images/ct07-boot64-v3.img out/ct07-boot64-v3-pcm.img --kernel kernel/src/arch/arm64/boot/Image
```

Перепаковщик переиспользует оригинальный DTB и базовый initramfs из входного образа. Включает boot/init и boot/setup. Самостоятельно он создаёт шаблон без доступа по SSH. Для персонализации замените шаблон в отдельной копии images/ и запустите prepare.py. Пересборка с нуля всех пакетов rootfs в этом репозитории не автоматизирована.

## Проверки

После `python3 prepare.py --root` запустите `bash tests/check.sh`. Нужны GCC, UBSan и e2fsprogs. Для проверок QEMU задайте QEMU_KERNEL абсолютным путём к Image для ARM64 virt с поддержкой armv7 compat, ext4, initrd, virtio-blk, virtio-net, virtio-rng и консоли PL011. При тестировании использовалось Linux 6.6.70. Виртуальная машина проверяет userspace. Драйверы MediaTek проверяются на телефоне.

## Дополнения

Для локальной сборки положите рядом с каталогом проекта распакованные gcc-linaro-4.9.4-2017.01-x86_64_arm-linux-gnueabi и gcc-linaro-4.9.4-2017.01-x86_64_aarch64-linux-gnu.

* Для Wi-Fi используйте [mtk-oss](https://github.com/nomorecoolnicknames/mtk-oss/tree/f0dde32ff2a6e1ccd9592ff52b2ce7bffed7ec39) в соседнем каталоге ../mtk-oss и запустите `bash wifi/build.sh`. Скрипт адаптирует wmt_loader под Linux и собирает launcher. Лицензия Apache 2.0 приведена в wifi/LICENSE.mtk-oss. Двоичные файлы firmware берутся с вашего CT07.
* Для XFCE распакуйте архив дополнений из релиза. Сборка `bash xfce/build.sh` использует заголовки X11 и XTest с ПК, musl-dev и linux-headers через apk-tools 3 для armv7. Путь до хостовой программы apk можно задать переменной APK. Список основных пакетов лежит в xfce/packages.
* Rootfs использует Nura edge / postmarketOS, графическое окружение использует Alpine edge main и community. Списки версий установленных пакетов доступны через `apk info -v` в каждом окружении. Компоненты распространяются на условиях своих лицензий.
