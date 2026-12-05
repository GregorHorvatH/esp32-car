#!/usr/bin/env python3
"""Читання / запис MAC-адреси «господаря» в контролері PS3 (DualShock 3) через USB.

  python ps3_mac.py                         # лише прочитати
  python ps3_mac.py --set 08:a6:f7:bb:7d:ae # записати нову адресу (Bluetooth MAC ESP32)

Потрібен пакет hidapi:  pip install hidapi
"""
import sys

import hid

VID, PID = 0x054C, 0x0268      # Sony PLAYSTATION(R)3 Controller
REPORT_ID = 0xF5               # службовий feature report з MAC-адресою господаря


def fmt(mac_bytes):
    return ":".join(f"{b:02x}" for b in mac_bytes)


def read_master(dev):
    rep = dev.get_feature_report(REPORT_ID, 8)
    return rep[2:8]


def main():
    dev = hid.device()
    try:
        dev.open(VID, PID)
    except OSError as e:
        sys.exit(f"Контролер {VID:04x}:{PID:04x} не знайдено або немає доступу: {e}")

    print("Записана MAC господаря:", fmt(read_master(dev)))

    if len(sys.argv) == 3 and sys.argv[1] == "--set":
        new = bytes.fromhex(sys.argv[2].replace(":", "").replace("-", ""))
        if len(new) != 6:
            sys.exit("MAC має складатися з 6 байтів, напр. 08:a6:f7:bb:7d:ae")
        dev.send_feature_report([REPORT_ID, 0x00] + list(new))
        print("Нова MAC господаря:  ", fmt(read_master(dev)))

    dev.close()


if __name__ == "__main__":
    main()
