#!/bin/bash
# Створює esp32_camera/secrets.h і esp32_car/secrets.h з файлу .env у корені проєкту.
# Обидва secrets.h — у .gitignore. Запускати після кожної зміни .env
# (tools/ota_*.sh і tools/upload_fs.sh викликають цей скрипт самі).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ENV="$ROOT/.env"
if [ ! -f "$ENV" ]; then
  echo "Немає $ENV — скопіюйте .env.example в .env і впишіть свої значення" >&2
  exit 1
fi
python3 -I - "$ENV" "$ROOT/esp32_camera/secrets.h" "$ROOT/esp32_car/secrets.h" <<'PY'
import sys, re, os
env = {}
for line in open(sys.argv[1], encoding="utf-8"):
    m = re.match(r'\s*([A-Z_][A-Z0-9_]*)\s*=\s*(.*?)\s*$', line)
    if not m or line.lstrip().startswith("#"): continue
    v = m.group(2)
    if len(v) >= 2 and v[0] == v[-1] and v[0] in "\"'": v = v[1:-1]
    env[m.group(1)] = v
need = ["WIFI_SSID", "WIFI_PASS", "AP_PASS", "OTA_PASSWORD"]
miss = [k for k in need if k not in env]
if miss: sys.exit(f".env: немає {', '.join(miss)}")
if len(env["AP_PASS"]) < 8: sys.exit(".env: AP_PASS має бути щонайменше 8 символів")
c = lambda s: '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'
body = "// Згенеровано tools/gen_secrets.sh з .env — не редагувати й не комітити.\n#pragma once\n"
body += "".join(f"#define SECRET_{k} {c(env[k])}\n" for k in need)
for out in sys.argv[2:]:
    old = open(out, encoding="utf-8").read() if os.path.exists(out) else None
    if old != body:                       # не чіпаємо файл без змін — не буде зайвої перезбірки
        with open(out, "w", encoding="utf-8") as f: f.write(body)
        os.chmod(out, 0o600)
PY
