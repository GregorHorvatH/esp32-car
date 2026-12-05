#!/bin/bash
# Збирає прошивку машинки і заливає її через камеру (камера передає машинці по дроту).
#   tools/ota_car.sh                 # камера 192.168.0.230
#   tools/ota_car.sh 192.168.4.1     # інша адреса камери
# Машинка має бути вже прошита по USB зі схемою Minimal SPIFFS (два слоти прошивки).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
CAM="${1:-192.168.0.230}"
"$HERE/gen_secrets.sh"
CLI="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
BUILD="$(mktemp -d)"
trap 'rm -rf "$BUILD"' EXIT

"$CLI" compile --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs --output-dir "$BUILD" "$HERE/../esp32_car" | tail -1
BIN="$BUILD/esp32_car.ino.bin"
echo "Надсилаю камері $(($(stat -f%z "$BIN") / 1024)) КБ..."
RESP="$(curl -s -w '\n%{http_code}' --data-binary @"$BIN" -H 'Content-Type: application/octet-stream' "http://$CAM/car/update")"
CODE="$(tail -1 <<<"$RESP")"
if [ "$CODE" != 200 ]; then echo "Камера відмовила ($CODE): $(head -1 <<<"$RESP")" >&2; exit 1; fi

LAST=""
while true; do
  S="$(curl -s -m 3 "http://$CAM/car/status" || true)"
  ST="$(sed -n 's/.*"st":"\([a-z]*\)".*/\1/p' <<<"$S")"
  PCT="$(sed -n 's/.*"pct":\([0-9]*\).*/\1/p' <<<"$S")"
  LINE="$ST $PCT%"
  if [ "$LINE" != "$LAST" ]; then printf '\r%-40s' "$LINE"; LAST="$LINE"; fi
  case "$ST" in
    done)  echo; echo "Готово за $(sed -n 's/.*"secs":\([0-9]*\).*/\1/p' <<<"$S") с, машинка перезапустилась."; exit 0 ;;
    error) echo; echo "Помилка: $(sed -n 's/.*"msg":"\([^"]*\)".*/\1/p' <<<"$S")" >&2; exit 1 ;;
  esac
  sleep 0.5
done
