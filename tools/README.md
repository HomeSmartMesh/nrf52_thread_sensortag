# Tools

The scripts require Python ≥ 3.10 and are run from the repository root.

## `provision.py`

Prints the device ID and joiner PSKd of a connected Sensor Tag. The PSKd is computed exactly as in the firmware ([`firmware/app/src/conn.c`](../firmware/app/src/conn.c)): the lower 40 bits of `FICR.ER[0..1]`, encoded with the alphabet `0123456789ABCDEFGHJKLMNPRSTUVWXY`.

**Requirements:** `nrfjprog` (nRF Command Line Tools) in `PATH` and a J-Link connected to the sensor via SWD. With `--er` and `--deviceid`, the script runs without hardware.

```sh
python tools/provision.py
python tools/provision.py --snr 683000000
python tools/provision.py --er 0x11223344,0x55667788 --deviceid 0x12345678,0x9abcdef0
```

| Argument | Meaning |
|---|---|
| `--snr` | J-Link serial number, if more than one is connected |
| `--er A,B` | use the given `FICR.ER[0]`, `FICR.ER[1]` instead of reading them |
| `--deviceid A,B` | use the given `FICR.DEVICEID[0]`, `[1]` instead of reading them |
| `--length N` | PSKd length; must match `CONFIG_SENSORTAG_PSKD_LENGTH` (default 8) |

The script only reads and never modifies the chip. If `CONFIG_SENSORTAG_JOINER_PSKD` is set in the firmware, that fixed value applies and the script's output is irrelevant.

Verified on hardware with a J-Link via `nrfjprog`: the border router accepted the printed PSKd and the join succeeded.

## `udp_listen.py`

Test receiver: listens on UDP, decodes packets according to [PROTOCOL.md](../PROTOCOL.md) (including the legacy text format) and prints one line per packet. With `--advertise`, it announces itself via mDNS as `_sensortag._udp`, just like the Home Assistant integration. This allows testing the firmware without Home Assistant.

**Requirements:** For `--advertise`, the `zeroconf` package (`pip install -r requirements-dev.txt`). The decoder is taken from [`custom_components/thread_sensortag/protocol.py`](../custom_components/thread_sensortag/protocol.py); Home Assistant is not needed.

```sh
python tools/udp_listen.py
python tools/udp_listen.py --advertise --raw
```

| Argument | Meaning |
|---|---|
| `--port N` | receive port (default 4141) |
| `--advertise` | mDNS announcement with the computer's routable IPv6 addresses |
| `--raw` | additionally print the packet as hex |

Stop with Ctrl+C; the mDNS announcement is withdrawn. The port must not be in use by Home Assistant or the udp2mqtt add-on at the same time.

Example output for test vector A from PROTOCOL.md, sent via loopback:

```text
listening on UDP [::]:4141
13:20:46 123456789ABCDEF0 seq=42 T=21.37 C RH=45.67 % p=1013.25 hPa L=123.45 lx V=2.987 V rssi=-67 txerr=0 reset=power_on from [::1]
    53 54 01 1f 2a 00 78 56 34 12 f0 de bc 9a 59 08 d7 11 cd 8b 01 00 39 30 00 00 ab 0b bd 00 00 1e 00
```

The second line appears only with `--raw`. Set flags are appended as `BUTTON`, `FIRST` or `LEGACY`.

Invalid packets are shown as `invalid packet (...)`.

## `ppk_record.py`

Records the sensor's current with a Nordic Power Profiler Kit II (PPK2) in source meter mode and writes one CSV line per second (supply voltage, average, minimum and maximum current). Results and method: [docs/power-measurements.md](../docs/power-measurements.md).

**Requirements:** `ppk2-api` (`pip install -r requirements-dev.txt`). Connect VOUT and GND of the PPK2 to the battery contacts, with the battery removed. The PPK2 powers the sensor only while the script runs, so each run starts with a power cycle. Disconnect the debugger before measuring.

```sh
python tools/ppk_record.py --duration 1800 run.csv
python tools/ppk_record.py --sweep 3000:1700:100:120 --back sweep.csv
```

| Option | Meaning |
|---|---|
| `--port PORT` | PPK2 serial port (default: first PPK2 found) |
| `--voltage MV` | supply voltage in mV (default 3000) |
| `--duration S` | recording time without `--sweep` (default 120 s) |
| `--sweep START:STOP:STEP:HOLD` | step the supply from START to STOP mV in STEP mV, HOLD s per step |
| `--settle S` | time at `--voltage` before the sweep starts (default 120 s), so the sensor can attach |
| `--back` | step back up to START after reaching STOP |

Stop early with Ctrl+C; the output is switched off.
