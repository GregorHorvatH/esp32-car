#!/bin/bash
# Заливає теку data/ проєкту в розділ LittleFS плати.
# Прошивка при цьому не змінюється (і навпаки: прошивка з Arduino IDE не стирає ці файли).
#
#   tools/upload_fs.sh                       # машинка, порт знайдеться сам (/dev/cu.wchusbserial*)
#   tools/upload_fs.sh camera                # модуль камери
#   tools/upload_fs.sh camera /dev/cu.xxx    # або вказати порт явно
#   tools/upload_fs.sh camera ota            # камера по Wi-Fi (192.168.0.230), без USB
#   tools/upload_fs.sh camera 192.168.4.1    # по Wi-Fi на іншу адресу
# HTML/CSS/JS стискаються gzip — сервер віддає .gz-версію автоматично.
set -euo pipefail

TARGET=car
case "${1:-}" in car|camera) TARGET="$1"; shift ;; esac

if [ "$TARGET" = camera ]; then
  # Розділ "spiffs" схеми 8M (default_8MB.csv): offset 0x670000, size 0x180000
  FS_OFFSET=0x670000; FS_SIZE=0x180000; BAUD=460800; PROJECT=esp32_camera
else
  # Розділ "spiffs" схеми Huge APP (huge_app.csv): offset 0x310000, size 0xE0000
  FS_OFFSET=0x310000; FS_SIZE=0xE0000; BAUD=921600; PROJECT=esp32_car
fi

HERE="$(cd "$(dirname "$0")" && pwd)"
DATA="$HERE/../$PROJECT/data"
TOOLS="$HOME/Library/Arduino15/packages/esp32/tools"
MKLITTLEFS="$(ls -d "$TOOLS"/mklittlefs/*/mklittlefs | tail -1)"
ESPTOOL="$(ls -d "$TOOLS"/esptool_py/*/esptool | tail -1)"

PORT="${1:-}"
OTA_IP=""
if [ "$PORT" = ota ]; then OTA_IP=192.168.0.230
elif [[ "$PORT" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]]; then OTA_IP="$PORT"
fi
if [ -n "$OTA_IP" ] && [ "$TARGET" != camera ]; then echo "По Wi-Fi можна заливати лише камеру" >&2; exit 1; fi
if [ -z "$OTA_IP" ]; then
  PORT="${PORT:-$(ls /dev/cu.wchusbserial* 2>/dev/null | head -1 || true)}"
  if [ -z "$PORT" ]; then echo "Не знайдено порт плати (/dev/cu.wchusbserial*)" >&2; exit 1; fi
fi

BUILD="$(mktemp -d)"
trap 'rm -rf "$BUILD"' EXIT
# мелодії для звуку на сторінці — завжди свіжі з прошивки машинки
if [ "$TARGET" = camera ]; then python3 "$HERE/gen_melodies.py"; fi
mkdir "$BUILD/fs"
cp -R "$DATA"/. "$BUILD/fs/"
find "$BUILD/fs" -type f \( -name '*.html' -o -name '*.css' -o -name '*.js' -o -name '*.json' -o -name '*.svg' \) \
  -exec gzip -9 -n {} \;

"$MKLITTLEFS" -c "$BUILD/fs" -b 4096 -p 256 -s "$FS_SIZE" "$BUILD/fs.bin" >/dev/null
if [ -n "$OTA_IP" ]; then
  ESPOTA="$(ls "$HOME"/Library/Arduino15/packages/esp32/hardware/esp32/*/tools/espota.py | tail -1)"
  PASS="$(sed -n 's/^OTA_PASSWORD="\{0,1\}\([^"]*\)"\{0,1\}$/\1/p' "$HERE/../.env")"
  echo "Образ LittleFS: $(du -sh "$BUILD/fs" | cut -f1) файлів → Wi-Fi $OTA_IP"
  for try in 1 2 3; do
    python3 "$ESPOTA" -i "$OTA_IP" -a "$PASS" -s -f "$BUILD/fs.bin" && exit 0
    echo "Спроба $try не вдалася, повтор..." >&2; sleep 3
  done
  exit 1
fi
echo "Образ LittleFS: $(du -sh "$BUILD/fs" | cut -f1) файлів → порт $PORT"
"$ESPTOOL" --chip esp32 --port "$PORT" --baud "$BAUD" write-flash "$FS_OFFSET" "$BUILD/fs.bin"
