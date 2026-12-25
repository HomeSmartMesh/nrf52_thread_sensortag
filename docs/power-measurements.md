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
| Estimated life on a CR2032 | 3–4 years indoors, see [Battery life](#battery-life) | – |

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

### Supply voltage sweep (3.0 V → 1.7 V → 3.0 V)

The supply was stepped down in 100 mV steps from 3.0 V to 1.7 V (the
nRF52840's minimum supply voltage) and back up, 120 s per step, that is four
reports per step. The reports were read from the Home Assistant history.

| Observation | Result |
|---|---|
| Reports received | 112 of 112, none lost, at every step |
| Resets / brownouts | none (no restart of the sequence, reset reason unchanged) |
| Sensor values marked invalid | none, down to 1.7 V |
| Temperature, humidity, pressure (MS8607) | unaffected by the supply voltage |
| Light (VEML6030) | reads about 15–20 % high at 1.7–1.8 V (6.4 lx → 7.5 lx), normal again above 1.9 V; the VEML6030 is specified from 2.5 V |
| Reported battery voltage | within 20 mV of the supply; lags one report, as specified (measured after the previous packet) |
| Sleep current | 2.85 µA at 3.0 V, 2.75 µA at 1.7 V |
| Average current | 5.3–6.8 µA at every step |
| Low-battery binary sensor (default 20 %) | on at 2.5 V, off again at 2.6 V |
| Battery level | 0 % at 2.0 V |

The sensor therefore keeps working over the whole specified supply range of
the nRF52840. A CR2032 is practically empty when its voltage under load falls
below about 2.0 V, so the cell, not the electronics, ends the battery life.
Below 1.9 V the light readings should not be trusted.

### Below the specified range (1.75 V → 1.4 V → 1.75 V)

A second sweep went below the nRF52840's specified minimum in 50 mV steps,
120 s per step.

| Supply | Behavior |
|---|---|
| 1.75–1.65 V | normal: reports every 30 s, all values valid, 2.8 µA sleep |
| 1.60 V | sleeps normally (2.8 µA) until the next measurement, then resets (brownout) at the start of the report, before transmitting |
| 1.60–1.40 V | stays in reset; the board draws a constant 0.39–0.46 mA, no radio activity |
| back to 1.65 V | restarts by itself: reset reason power-on, 10 s pause, attach, reports resume within 20 s |

The effective brownout threshold is therefore between 1.60 V and 1.65 V under
load. Two side effects:

- While the nRF52840 is held in reset, the board draws about 150 times its
  sleep current. A source that sits just below the threshold, such as a weak
  harvester charging a capacitor connected directly to the sensor, would be
  drained instead of recovering. Supply the sensor through an output that
  switches off below a threshold with hysteresis (for example the regulated
  outputs of an energy-harvesting PMIC), not directly from the storage
  element.
- At 1.65 V the current during the power-on pause was 33 µA instead of 3 µA,
  and the first light reading after the restart was about half the true value.
  Neither occurs at the specified supply voltages.

## Battery life

Dividing the nominal capacity of a CR2032 (about 220 mAh) by the measured
average of 5.5 µA gives 4.5 years. That is an upper bound; a real cell
delivers less:

| Factor | Effect |
|---|---|
| Pulse load | The nominal capacity applies to a small continuous load (about 0.2 mA to 2.0 V). The sensor draws 24 mA pulses while transmitting. The cell's internal resistance (about 10–30 Ω when new, rising towards the end of life) makes the voltage drop by several hundred millivolts during a pulse, partly buffered by the board's capacitors. The sensor resets once the voltage under load falls below about 1.6 V, which happens while the cell still has some charge left. |
| Temperature | Below 0 °C the internal resistance rises strongly, so the pulse voltage drops are larger. |
| Radio link | Measured with the best link quality to the parent. A weaker link means retransmissions and more charge per report. |
| Network outages | Without a parent, the sensor retries attaching with increasing backoff (up to 2 h). Each attempt costs a few millicoulombs. A long border router outage raises the average current while it lasts. |
| Self-discharge | About 1 % per year for lithium coin cells; negligible. |

Assuming 180–200 mAh usable capacity and a 10 % margin for attach events and
retransmissions, the expected life is **3–4 years indoors** and rather 2–3
years outdoors in the cold. The reported battery voltage is measured right
after a transmission, so it shows the voltage under load; comparing it with
the cell's open-circuit voltage shows how much the pulses pull it down.

## Repeating the measurement

```sh
pip install ppk2-api
python tools/ppk_record.py --duration 1800 run.csv
```

[`tools/ppk_record.py`](../tools/ppk_record.py) powers the sensor while it
runs; the PPK2 switches its output off when the script ends. Flash the sensor
first, disconnect the debugger, then start the script, which also performs the
power cycle. The voltage sweep above was recorded with:

```sh
python tools/ppk_record.py --sweep 3000:1700:100:120 --back sweep.csv
```

See [tools/README.md](../tools/README.md#ppk_recordpy) for the
options.
