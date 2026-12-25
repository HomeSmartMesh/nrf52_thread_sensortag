# Firmware

Zephyr application for the Thread Sensor Tag, built with the nRF Connect SDK v3.4.3. Background on the design and the state machine is in [docs/architecture.md](../../docs/architecture.md).

## Features

- Thread Minimal End Device running as a Sleepy End Device (OpenThread, Thread 1.4), commissioned as a joiner with a device-specific PSKd
- Measurement every 30 s: MS8607 (temperature, humidity, pressure), VEML6030 (illuminance with automatic range selection), supply voltage via the SAADC
- One UDP packet per measurement in the format defined in [PROTOCOL.md](../../PROTOCOL.md)
- Destination found via DNS-SD (`_sensortag._udp`), or configured as a fixed address
- Limited join, attach and restart attempts, hardware watchdog, System OFF if commissioning fails

## Source code

| File | Purpose |
|---|---|
| [`src/main.c`](src/main.c) | state machine, event loop, measurement cycle |
| [`src/conn.c`](src/conn.c) | OpenThread: link mode, joiner, PSKd, factory reset |
| [`src/collector.c`](src/collector.c) | DNS-SD resolution of the receiver, storing its address |
| [`src/report.c`](src/report.c) | build the packet and send it via UDP |
| [`src/sensors.c`](src/sensors.c) | measurement sequence, VDD measurement |
| [`src/ms8607.c`](src/ms8607.c), [`src/veml6030.c`](src/veml6030.c) | sensor drivers (direct I2C, without the Zephyr sensor API) |
| [`src/ui.c`](src/ui.c) | LEDs and button |
| [`src/power.c`](src/power.c) | reset reason, crash counter, watchdog, System OFF |
| [`Kconfig`](Kconfig) | application options |
| [`prj.conf`](prj.conf) | release configuration |
| [`overlay-debug.conf`](overlay-debug.conf) | logging via RTT |

## Building

Run the commands in the west topdir (the folder that contains `sensortag/`) with the NCS toolchain loaded. Setting up the toolchain is described in [docs/development.md](../../docs/development.md).

Release, without logging:

```sh
west build -b sensortag/nrf52840 -d build/release sensortag/firmware/app
```

Debug, with log output via SEGGER RTT:

```sh
west build -b sensortag/nrf52840 -d build/debug sensortag/firmware/app -- -DEXTRA_CONF_FILE=overlay-debug.conf
```

In PowerShell, quote the argument (`'-DEXTRA_CONF_FILE=overlay-debug.conf'`). Otherwise PowerShell splits it at the dot and CMake cannot find the file.

Output: `build/release/app/zephyr/zephyr.hex`. The build uses sysbuild without a bootloader, so this file is the complete image.

Options can be overridden at build time, for example:

```sh
west build -b sensortag/nrf52840 -d build/release sensortag/firmware/app -- -DCONFIG_SENSORTAG_INTERVAL_S=60
```

## Flashing

```sh
west flash -d build/release              # default runner: nrfutil
west flash -d build/release --runner jlink
```

Without `--erase`, the runner only erases the areas the image occupies. The storage partition holding the Thread dataset is therefore preserved. `west flash --erase` erases the whole chip and forces a new commissioning.

**Previously used chip:** If the storage partition still holds a dataset from an earlier network, the firmware does not open a join window but tries to attach to the old network. The log then shows only `Attach attempt … unsuccessful`. To fix this, flash once with `west flash --erase`, or hold the button for at least 5 s (factory reset).

Verified on hardware with a J-Link (`--runner jlink`, J-Link software V9.82) and the debug build: join, attach, DNS-SD resolution and sending work.

The debug build's log output can be read with the J-Link RTT Viewer or `JLinkRTTLogger`.

## Commissioning

1. Determine the PSKd and device ID with the programmer connected:

   ```sh
   python sensortag/tools/provision.py
   ```

   The PSKd is derived from the chip ID and never changes. Details: [tools/README.md](../../tools/README.md#provisionpy).
2. Allow a joiner on the border router, for example on an OpenThread Border Router:

   ```sh
   sudo ot-ctl commissioner start
   sudo ot-ctl commissioner joiner add '*' <PSKd> 600
   ```

3. Insert the battery. Without a dataset, the firmware opens a join window with three attempts: immediately, after 60 s and after a further 300 s. A short button press starts the next attempt immediately.
4. If the join succeeds, the LED blinks green twice. The sensor then appears in Home Assistant under "Discovered" ([integration](../../custom_components/thread_sensortag/README.md)).

If all three attempts fail, the LED blinks red three times and the chip enters System OFF. A button press wakes it up and opens a new join window.

After the first power-on, the firmware waits 10 s before using the radio ([rationale](../../docs/architecture.md#connection-logic)).

Afterwards, close the join window on the border router with `sudo ot-ctl commissioner stop`.

## Operation

| Action | State | Response |
|---|---|---|
| Power-on | – | 1× green |
| Short press | attached | 1× green, a measurement is sent immediately (flag `button`) |
| Short press | searching for a parent | 1× blue |
| Short press | radio pause (backoff) | 1× blue, immediate new connection attempt |
| Short press | join window | 2× blue, next join attempt immediately |
| Press ≥ 5 s | any | 3× red, factory reset (Thread dataset and stored receiver address are erased), then restart with a join window |
| – | join attempt starts | 1× blue |
| – | join succeeded | 2× green |
| – | join failed | 1× red; after the last attempt additionally 3× red and System OFF |

A blink lasts 40 ms; otherwise the LEDs stay off. `CONFIG_SENSORTAG_LED_FEEDBACK=n` disables all LED feedback.

## Configuration

All options are defined in [`Kconfig`](Kconfig).

| Option | Default | Meaning |
|---|---|---|
| `SENSORTAG_INTERVAL_S` | 30 | measurement interval in s (5–3600) |
| `SENSORTAG_UDP_PORT` | 4141 | destination port for a fixed address. With DNS-SD, the port comes from the SRV record. |
| `SENSORTAG_DEST_DNSSD` | y | find the destination via DNS-SD |
| `SENSORTAG_DEST_UNICAST` | n | fixed destination address `SENSORTAG_DEST_ADDR` |
| `SENSORTAG_DEST_MULTICAST` | n | send to `ff03::1` (only if Home Assistant runs on the border router host) |
| `SENSORTAG_RESOLVE_REFRESH_H` | 24 | interval for repeating the DNS-SD resolution, in h |
| `SENSORTAG_JOINER_PSKD` | empty | fixed PSKd. Empty means: derived from the chip ID |
| `SENSORTAG_PSKD_LENGTH` | 8 | length of the derived PSKd (6–12) |
| `SENSORTAG_JOIN_ATTEMPTS` | 3 | join attempts per window |
| `SENSORTAG_JOIN_RETRY_S` | 60 | pause before the 2nd attempt; each further one ×5 |
| `SENSORTAG_DETACH_GIVEUP_MIN` | 60 | radio off after this many minutes without a parent |
| `SENSORTAG_BACKOFF_MIN_MIN` / `_MAX_MIN` | 15 / 120 | duration of the radio pause in min, doubling |
| `SENSORTAG_POWERON_SETTLE_S` | 10 | wait time after power-on/brownout |
| `SENSORTAG_WDT_TIMEOUT_S` | 120 | watchdog timeout |
| `SENSORTAG_LED_FEEDBACK` | y | LED feedback |

The Thread parameters are in [`prj.conf`](prj.conf): poll period 236 s, child timeout 240 s, no child supervision, TX power 0 dBm.

The `SENSORTAG_DEST_UNICAST` and `SENSORTAG_DEST_MULTICAST` variants have not been built or tested yet.

## Current consumption

> Not measured yet. The targets come from the design phase.

| Quantity | Target |
|---|---|
| Sleep current (attached, between two measurements) | < 3 µA |
| Average over 30 min attached, 30 s interval | < 8 µA |

Measurement setup: PPK2 in source meter mode with 3.0 V at the battery contacts, release build, programmer disconnected. A connected debugger or the debug build with RTT distorts the measurement.
