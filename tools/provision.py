#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Print device ID and joiner PSKd of a connected sensor tag.

Reads FICR.DEVICEID and FICR.ER over SWD with nrfjprog (J-Link) and derives
the per-device PSKd exactly like the firmware (app/src/conn.c).

Usage:
  python tools/provision.py                      # read via nrfjprog
  python tools/provision.py --snr 683000000      # select a J-Link
  python tools/provision.py --er 0x11223344,0x55667788 --deviceid 0x12345678,0x9abcdef0
"""

from __future__ import annotations

import argparse
import re
import subprocess

FICR_DEVICEID = 0x10000060
FICR_ER = 0x10000080
ALPHABET = "0123456789ABCDEFGHJKLMNPRSTUVWXY"  # no I, O, Q, Z


def pskd_from_er(er0: int, er1: int, length: int = 8) -> str:
    bits = (er1 << 32) | er0
    out = []
    for _ in range(length):
        out.append(ALPHABET[bits & 0x1F])
        bits >>= 5
    return "".join(out)


def read_words(address: int, snr: str | None) -> tuple[int, int]:
    cmd = ["nrfjprog", "--memrd", hex(address), "--w", "32", "--n", "8"]
    if snr:
        cmd += ["--snr", snr]
    out = subprocess.run(cmd, check=True, capture_output=True, text=True).stdout
    words = re.findall(r"\b[0-9A-Fa-f]{8}\b", out.split(":", 1)[1])
    return int(words[0], 16), int(words[1], 16)


def parse_pair(text: str) -> tuple[int, int]:
    a, b = text.split(",")
    return int(a, 0), int(b, 0)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--snr", help="J-Link serial number")
    parser.add_argument("--er", type=parse_pair, help="FICR.ER[0],ER[1] instead of reading")
    parser.add_argument("--deviceid", type=parse_pair, help="FICR.DEVICEID[0],[1] instead of reading")
    parser.add_argument("--length", type=int, default=8, help="CONFIG_SENSORTAG_PSKD_LENGTH")
    args = parser.parse_args()

    er = args.er or read_words(FICR_ER, args.snr)
    dev = args.deviceid or read_words(FICR_DEVICEID, args.snr)

    print(f"Device ID : {dev[0]:08X}{dev[1]:08X}")
    print(f"PSKd      : {pskd_from_er(*er, length=args.length)}")


if __name__ == "__main__":
    main()
