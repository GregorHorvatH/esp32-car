# Доступ до машинки через інтернет

```
телефон ──HTTPS──► Tailscale Funnel ──► ПК (DietPi): server.js на 127.0.0.1:8080 ──Wi‑Fi──► камера 192.168.0.230
```

- **Tailscale Funnel** дає публічну адресу `https://<ім'я-пк>.<tailnet>.ts.net`. Порти на роутері відкривати не треба.
- **server.js** відповідає за вхід за логіном і паролем, роздає одне відео всім глядачам і допускає лише одного водія. Глядач може попросити керування: водій бачить запит на відео й натискає «Віддати» або «Ні». Якщо водій 20 с нічого не робить, керування переходить саме; без відповіді запит згасає за хвилину.
- Прошивка машинки й OTA камери звідси недоступні, лише вдома напряму (http://192.168.0.230).

## Запуск на Mac (тимчасово, вручну)

Gateway запускається двома командами. Перша запускає сам посередник; він працює, доки відкритий термінал, а зупиняє його Ctrl+C:

```bash
cd ~/Documents/dev/arduino/gateway && node server.js
```

Друга, в іншому вікні терміналу, відкриває доступ з інтернету через Tailscale Funnel і працює у фоні:

```bash
/Applications/Tailscale.app/Contents/MacOS/Tailscale funnel --bg 8080
```

Публічну адресу `https://….ts.net` показує команда:

```bash
/Applications/Tailscale.app/Contents/MacOS/Tailscale funnel status
```

Щоб вимкнути доступ з інтернету:

```bash
/Applications/Tailscale.app/Contents/MacOS/Tailscale funnel --https=443 off
```

Користувачі створюються так само, як на ПК (див. крок 3 нижче), командами в теці `~/Documents/dev/arduino/gateway`.

## Встановлення на ПК (DietPi / Debian)

1. **Node.js 18+**: `dietpi-software install 9` або `sudo apt install nodejs npm`. Перевірити: `node -v`.
2. **Скопіювати теку** `gateway/` на ПК (з Мака):
   ```bash
   scp -r gateway/server.js gateway/package.json gateway/car-gateway.service <ПК>:/opt/car-gateway/
   ```
   Потім на ПК:
   ```bash
   cd /opt/car-gateway && npm install --omit=dev
   ```
3. **Користувачі.** `adduser` і `passwd` питають пароль у терміналі (приховано, двічі, мінімум 8 символів). Якщо натиснути Enter, пароль згенерується й покажеться один раз. Сервер підхоплює зміни сам, перезапускати не треба:
   ```bash
   cd /opt/car-gateway
   node server.js adduser Мама
   node server.js passwd Мама    # новий пароль (старі входи скидаються)
   node server.js deluser Мама
   node server.js users
   ```
4. **Служба.** Запускається сама після ввімкнення ПК:
   ```bash
   sudo useradd -r -s /usr/sbin/nologin cargw
   sudo chown -R cargw /opt/car-gateway
   sudo cp /opt/car-gateway/car-gateway.service /etc/systemd/system/
   sudo systemctl enable --now car-gateway
   journalctl -u car-gateway -f
   ```
   Після `chown` команди керування користувачами (крок 3) виконувати від імені `cargw`:
   ```bash
   sudo -u cargw node server.js adduser Ім'я
   ```
   Служба підхоплює зміни сама.
5. **Публічна адреса.** Funnel треба один раз дозволити в адмінці Tailscale: розділ Access controls, атрибут `funnel`. Команда `tailscale funnel` сама підкаже посилання, якщо його ще не дозволено.
   ```bash
   sudo tailscale funnel --bg 8080
   tailscale funnel status          # тут видно адресу https://….ts.net
   ```
   Вимкнути: `sudo tailscale funnel --https=443 off`.

## Налаштування (змінні в car-gateway.service)

| Змінна | Типово | Що це |
|---|---|---|
| `CAMERA` | 192.168.0.230 | адреса камери в домашній мережі |
| `PORT` | 8080 | порт посередника (його й віддаємо Funnel) |
| `BIND` | 127.0.0.1 | слухати лише локально. Funnel працює через localhost, тож ззовні напряму сюди не потрапити |
| `COOKIE_SECURE` | 1 | cookie лише через HTTPS. Для перевірки без HTTPS — `0` |
| `DATA_DIR` | тека скрипта | де лежать `users.json`, `sessions.json`, `access.log` |

## Безпека

- **Паролі** зберігаються лише як хеші (scrypt). Згенерований пароль показується один раз.
- **Вхід** запам'ятовується на 30 днів (cookie `HttpOnly`, `Secure`). «Вийти» є в шапці сторінки.
- **Захист від підбору:** після 5 невдалих спроб за 15 хв вхід блокується на 15 хв для цього логіна й цієї адреси.
  - Через це хтось чужий може тимчасово заблокувати вхід члену сім'ї.
  - Блокування знімається перезапуском служби: `sudo systemctl restart car-gateway`.
- **Журнал** входів і того, хто керував, пишеться в `access.log`.
- **WebSocket** приймається лише зі своєї сторінки (перевірка Origin) і лише з дійсною сесією.
- **Команди** проходять лише від того, хто зараз керує, і лише дозволені (рух, серво, музика, гудок, налаштування камери).
