#!/bin/bash
# Заливає зібрану прошивку камери по Wi-Fi (без USB).
#   tools/ota_camera.sh               # зібрати й залити на 192.168.0.230
#   tools/ota_camera.sh 192.168.4.1   # інша адреса
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
IP="${1:-192.168.0.230}"
PASS="$(sed -n 's/^OTA_PASSWORD="\{0,1\}\([^"]*\)"\{0,1\}$/\1/p' "$HERE/../.env")"
"$HERE/gen_secrets.sh"
CLI="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
ESPOTA="$(ls "$HOME"/Library/Arduino15/packages/esp32/hardware/esp32/*/tools/espota.py | tail -1)"
BUILD="$(mktemp -d)"
trap 'rm -rf "$BUILD"' EXIT
"$CLI" compile --fqbn "esp32:esp32:esp32:FlashSize=8M,PartitionScheme=default_8MB,PSRAM=disabled" \
  --output-dir "$BUILD" "$HERE/../esp32_camera" | tail -2
# Передача по Wi-Fi іноді обривається — до трьох спроб
for try in 1 2 3; do
  python3 "$ESPOTA" -i "$IP" -a "$PASS" -r -f "$BUILD/esp32_camera.ino.bin" && exit 0
  echo "Спроба $try не вдалася, повтор..." >&2; sleep 3
done
exit 1
