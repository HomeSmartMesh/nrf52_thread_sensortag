# Power measurements

Measured current consumption of the sensor tag, with the method to repeat the
measurement. The design decisions behind these numbers are described in
[architecture.md](architecture.md#power-design).

## Summary

| Quantity | Result | Target |
|---|---|---|
| Sleep current (between radio events) | **2.8 µA** | < 3 µA |
| Average current, 30 s report interval | **5.5 µA** | < 8 µA |
| Peak current (radio TX) | 24 mA | – |
| Charge per radio event | 19–142 µC, median 74 µC | – |
| Estimated life on a CR2032 (≈ 220 mAh) | about 4.5 years, without self-discharge | – |

Firmware: release build (no logging), nRF Connect SDK v3.4.3, default
configuration (30 s interval, poll period 236 s, TX power 0 dBm).

## Setup

- Nordic Power Profiler Kit II (PPK2) in **source meter** mode at **3.0 V**,
  VOUT and GND on the battery contacts, battery removed.
- The sensor was commissioned before and attached to an OpenThread Border
  Router; reports went to Home Assistant.
- The SWD debugger was disconnected during the measurement. After a debug
  session the nRF52840 keeps its debug interface powered (about 1 mA) until the
  supply is switched off, so the supply was power-cycled after flashing.
- Sampling rate 100 kHz, reduced to one average/minimum/maximum per second.

## Results

### Normal operation (30 min)

| | |
|---|---|
| Duration | 1800 s |
| Average | 5.53 µA |
| Sleep floor | 2.79 µA |
| Radio events | 79 (one per 22.8 s: 60 reports plus data polls and Thread maintenance) |
| Contribution of the radio events | 2.73 µA |

About half of the average is the sleep floor, the other half the radio
traffic. Doubling the report interval to 60 s would bring the average to
roughly 4.2 µA.

### Start-up after power-on

| Phase | Duration | Current | Charge |
|---|---|---|---|
| Inrush when the supply is switched on | < 1 s | peak about 0.65 A | 1.5 mC |
| Power-on pause (`CONFIG_SENSORTAG_POWERON_SETTLE_S`) | 10 s | 3 µA | 0.03 mC |
| Attach and collector resolution | about 7 s | 0.06–0.7 mA, peaks 25 mA | 1.3 mC |
| Total until attached | about 18 s | | 2.9 mC |

The power-on pause is meant to let a weak cell recover before the first radio
pulse. In the first measurement the radio was receiving during the pause
(6.3 mA, 63 mC per power-on), because the OpenThread interface was enabled
before it. The firmware now enables it after the pause.

About 60 s after attaching, one radio event of 1–4 mC occurs without a report.
It was seen in both start-up measurements and did not recur in the 30 min run,
so it costs about as much as 50 reports once per attach. Its cause (likely
Thread maintenance traffic after attaching) has not been analysed yet.

## Repeating the measurement

```sh
pip install ppk2-api
python tools/ppk_record.py --duration 1800 run.csv
```

[`tools/ppk_record.py`](../tools/ppk_record.py) powers the sensor while it
runs; the PPK2 switches its output off when the script ends. Flash the sensor
first, disconnect the debugger, then start the script, which also performs the
power cycle. See [tools/README.md](../tools/README.md#ppk_recordpy) for the
options.
