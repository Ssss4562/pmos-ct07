# CT07 Downstream · XFCE ARM64

Комплект для Ctyon CT07 с MT6737T, SPI 240×320 и штатным LK. Ядро Linux 3.18.140 #2 aarch64 с исправлением PCM, загрузочная система и обычная SSH-оболочка v3 Nura / postmarketOS armv7. XFCE 4.20 запускается автоматически от пользователя ct07 в Alpine 3.22 aarch64 на tty2. Включены Thunar, Firefox ESR, Fastfetch, раскладка кнопочной клавиатуры, индикатор батареи и ALSA.

**Это полная установка. Запись userdata удалит все находящиеся там данные.** Если на телефоне уже есть v3, Android или Buildroot, сохраните рабочую копию boot и данные до изменения разделов. Сохраните также NVRAM и nvdata. Для этого комплекта нужен именно его boot и именно его rootfs. В boot проверяется UUID файловой системы.

## Файлы

Скачайте из [релиза v4.0.0-ml.3](https://github.com/Ssss4562/pmos-ct07/releases/tag/v4.0.0-ml.3) все три файла в пустой каталог. На Linux можно использовать следующие команды.

```sh
gh release download v4.0.0-ml.3 -R Ssss4562/pmos-ct07 \
  -p ct07-downstream-boot64.img -p ct07-rootfs-xfce.ext4.zst -p SHA256SUMS-downstream
sha256sum -c SHA256SUMS-downstream &&
  zstd -d ct07-rootfs-xfce.ext4.zst &&
  e2fsck -fn ct07-rootfs-xfce.ext4
```

Дождитесь успешной проверки. Сверьте модель, разметку и размер разделов с родным scatter. Для проверенной платы userdata соответствует mmcblk0p22. При отличиях разметки остановитесь. В режиме **Download Only** в SP Flash Tool выберите только две строки.

| Раздел | Что выбрать |
|---|---|
| boot | `ct07-downstream-boot64.img` |
| userdata | `ct07-rootfs-xfce.ext4` после распаковки, 1536 МиБ, raw ext4 |

Не выбирайте preloader или форматирование. Не используйте файлы ML3 Live и v3 PCM из того же релиза для прошивки. Для нового комплекта не нужен старый `prepare.py`.

## Первый запуск и SSH

1. На экране на 25 секунд появится временный пароль из 16 шестнадцатеричных символов. Затем автоматически запускается XFCE. Первичная подготовка кэшей занимает дополнительное время. Пока пароль не заменён, при каждом старте создаётся новый.
2. Подключите USB RNDIS к ПК. Адрес телефона `172.16.42.1`, ПК получает `172.16.42.2/24`. Проверьте `ip route get 172.16.42.1`. При первом входе подтвердите ключ хоста только при прямом подключении к своему устройству. Клиентский SSH-ключ не нужен.
3. Войдите по паролю с экрана и выполните `passwd` в основной SSH-оболочке. После смены пароля телефон сохраняет его, показ при загрузке прекращается. Если пропустили временный пароль, перезагрузите аппарат штатно. Не публикуйте фотографии экрана с паролем.

```sh
ssh -o PubkeyAuthentication=no -o UserKnownHostsFile=~/.ssh/known_hosts_ct07_downstream root@172.16.42.1
```

Для скриптов из новой версии репозитория в корне проекта на ПК выполните

```sh
export CT07_MODE=downstream
./phone 'uname -a; tail -12 /run/ct07-autostart.log'
./xfce/x 'apk --print-arch; fastfetch --version; xdotool getdisplaygeometry'
```

`./phone` ведёт отдельный список ключей хоста в `private/hosts_downstream`. На первом подключении он также попросит подтвердить ключ. Для установки пакетов XFCE используйте `./xfce/pkg`. Настройки Wi-Fi и закрытые файлы радиомодуля в комплект не включены. Для Wi-Fi нужны дополнения v3 и [файлы заводской прошивки](../wifi/firmware.sha256). Следуйте разделу Wi-Fi в [инструкции v3](../README.md#xfce-и-wi-fi) с `CT07_MODE=downstream`. Пропустите запуск `./xfce/up.sh`, рабочий стол уже установлен. Пакеты x11vnc и socat установлены. Сервер VNC при загрузке не открывается.

## Если что-то пошло не так

- Надпись RAM означает, что загрузчик Linux не перешёл на ожидаемый корень userdata. Проверьте совпадение пары файлов и UUID `9b586fcb-a3ae-4829-989c-5462d2d381de`. Временный пароль работает только в ROOT.
- При проблеме XFCE проверьте из USB SSH файлы `/run/ct07-autostart.log`, `/run/ct07-xorg.log`, `/run/ct07-desktop.log` и `/run/ct07-xkeys.log`. Команда `touch /opt/ct07-desktop/disabled` отключит автозапуск со следующей загрузки. Удаление этого маркера вернёт автозапуск.
- При автологине любой человек с физическим доступом видит рабочий стол. Firefox на старом ядре сообщает об ограничениях песочницы. Не вводите в нём важные пароли. Камера, голосовые вызовы и SMS в этом комплекте не поддерживаются.

## Сборка и проверка

Работайте в чистой копии репозитория на Linux. Понадобятся [инструменты сборки ARM64](../arm64/README.md), Python 3, zstd, util-linux, e2fsprogs, sudo и свободный loop. В `images/` нужны исходный опубликованный образ rootfs v3.0.0-rc.1 и публичный шаблон v3 PCM из ML3. Скрипт проверяет их контрольные суммы. Используйте пустой SDK без личных файлов. Список версий пакетов Alpine может измениться.

```sh
mkdir -p images out/downstream
gh release download v3.0.0-rc.1 -D images -p ct07-rootfs-v3.ext4.zst
gh release download v4.0.0-ml.3 -D images -p ct07-boot64-v3-pcm.img
export CT07_SDK="$PWD/out/downstream-sdk"
CT07_PACKAGES="$PWD/downstream/packages" ./arm64/build.sh
./downstream/prepare-boot.py images/ct07-boot64-v3-pcm.img out/downstream/ct07-downstream-boot64.img
./downstream/assemble "$CT07_SDK" images/ct07-rootfs-v3.ext4.zst out/downstream
QEMU_KERNEL=/path/to/virt/Image ./downstream/test-qemu.py \
  out/downstream/ct07-downstream-boot64.img out/downstream/ct07-rootfs-xfce.ext4
cd out/downstream
zstd -T2 -8 ct07-rootfs-xfce.ext4
sha256sum ct07-downstream-boot64.img ct07-rootfs-xfce.ext4.zst >SHA256SUMS-downstream
```

В QEMU используется отдельное ядро ARM64 virt с armv7 compat, ext4, initrd, virtio-blk, virtio-net, virtio-rng и PL011. Проверяется загрузка initramfs с переходом на копию ext4, вход в Dropbear по паролю и XFCE в Xvfb 240×320. Виртуальная плата не проверяет LK, драйверы MTK, SPI, физическую клавиатуру или зарядку. Новая пара файлов на телефоне пока не испытана.
