# Thread Sensor Tag – UDP report protocol v1

This document is the **single source of truth** for the packet format. The firmware
(`firmware/app/src/report.c`) and the decoder (`custom_components/thread_sensortag/protocol.py`)
must follow it. `tests/test_protocol.py` checks the test vectors below.

## Transport

| | |
|---|---|
| Transport | UDP over IPv6 (Thread → border router → LAN) |
| Port | `4141` (destination) |
| Destination | the `_sensortag._udp` service resolved via DNS-SD (default); alternatively a fixed unicast address or `ff03::1` |
| Direction | sensor → collector only, no ACK, no response |
| Size | exactly 33 bytes of payload, so it always fits into a single 802.15.4 frame |

## Packet layout (little-endian)

| Offset | Size | Type | Field | Unit / meaning |
|---:|---:|---|---|---|
| 0 | 2 | bytes | `magic` | always `"ST"` (`0x53 0x54`) |
| 2 | 1 | u8 | `version` | `1` |
| 3 | 1 | u8 | `flags` | see below |
| 4 | 2 | u16 | `seq` | sequence number, +1 per packet, wraps around; restarts at 0 after every reset |
| 6 | 4 | u32 | `dev_id_lo` | `NRF_FICR->DEVICEID[0]` |
| 10 | 4 | u32 | `dev_id_hi` | `NRF_FICR->DEVICEID[1]` |
| 14 | 2 | i16 | `temperature` | 0.01 °C |
| 16 | 2 | u16 | `humidity` | 0.01 %RH (temperature-compensated, clamped to 0…100 %) |
| 18 | 4 | u32 | `pressure` | Pa (= 0.01 hPa) |
| 22 | 4 | u32 | `light` | 0.01 lx |
| 26 | 2 | u16 | `vbat` | mV, measured right after the previous radio packet (under load) |
| 28 | 1 | i8 | `rssi` | dBm, average RSSI to the parent; `127` = unknown |
| 29 | 1 | u8 | `tx_errors` | number of failed transmissions since boot (saturates at 255) |
| 30 | 1 | u8 | `reset_reason` | cause of the last reset, see below |
| 31 | 2 | u16 | `interval` | configured measurement interval in s (for timeouts in the receiver) |

### `flags`

| Bit | Meaning when set |
|---:|---|
| 0 | `temperature` valid |
| 1 | `humidity` valid |
| 2 | `pressure` valid |
| 3 | `light` valid |
| 4 | `vbat` valid |
| 5 | packet was triggered by a button press |
| 6 | first packet after a reset |
| 7 | reserved (0) |

A field whose valid bit is 0 contains `0` and **must** be ignored by the receiver
(in Home Assistant: `unknown`). This lets the sensor keep sending when individual
sensors fail as the battery voltage drops.

### `reset_reason`

| Value | Meaning |
|---:|---|
| 0 | power-on / brownout |
| 1 | reset pin |
| 2 | watchdog |
| 3 | soft reset (e.g. after a factory reset) |
| 4 | CPU lockup |
| 5 | wake-up from System OFF (button) |
| 6 | debugger |
| 255 | unknown |

### Device ID

The receiver forms the device ID as a 16-digit hex string
`f"{dev_id_lo:08X}{dev_id_hi:08X}"`. This is exactly the UID of the old
firmware (`sprintf("%04lX%04lX", DEVICEID[0], DEVICEID[1])`), so devices keep
their identity when they are updated.

## Test vectors

### Vector A – all values valid

Values: seq=42, DEVICEID = `0x12345678`, `0x9ABCDEF0`, 21.37 °C, 45.67 %RH,
101325 Pa, 123.45 lx, 2987 mV, RSSI −67 dBm, 0 TX errors, reset = power-on,
interval 30 s, flags = `0x1F`.

```
53 54 01 1f 2a 00 78 56 34 12 f0 de bc 9a 59 08
d7 11 cd 8b 01 00 39 30 00 00 ab 0b bd 00 00 1e
00
```

### Vector B – light sensor failed, button press, first packet

Same as A, but `light` invalid (0), flags = `0x77`, reset = watchdog (2),
temperature −5.5 °C (`-550`).

```
53 54 01 77 2a 00 78 56 34 12 f0 de bc 9a da fd
d7 11 cd 8b 01 00 00 00 00 00 ab 0b bd 00 02 1e
00
```

## Versioning

New fields are only ever **appended**, and each addition increments `version`.
A receiver decodes the first 33 bytes of every version ≥ 1 according to this
layout and ignores any additional bytes.
