# Architecture

## System overview

```text
 Sensor Tag (SED)           Border router                LAN              Home Assistant
┌───────────────┐  802.15.4  ┌──────────────┐   IPv6   ┌───────┐   ┌───────────────────────┐
│ MS8607, VEML  │──────────▶│ OTBR / Apple │────────▶│       │──▶│ thread_sensortag      │
│ nRF52840      │  Thread    │ / Google     │         │       │   │  UDP :4141            │
└───────────────┘            │ DNS-SD proxy │◀── mDNS ─┤       │◀──│  mDNS _sensortag._udp │
                             └──────────────┘          └───────┘   └───────────────────────┘
```

1. The integration announces itself via mDNS as `_sensortag._udp` (port 4141, IPv6 addresses of the Home Assistant host).
2. After attaching, the sensor queries `_sensortag._udp.default.service.arpa.` at the border router. Its discovery proxy translates the query into mDNS.
3. The sensor stores the address and port (RAM and settings) and sends a packet as described in [PROTOCOL.md](../PROTOCOL.md) every 30 s.
4. The integration decodes the packet, matches it to a device by its device ID and updates the entities.

Alternatively, the firmware can be configured with a fixed destination: a unicast address, or `ff03::1` if Home Assistant runs on the border router host ([configuration](../firmware/app/README.md#configuration)).

## Power design

Measured results: [power-measurements.md](power-measurements.md).

| Decision | Rationale |
|---|---|
| Raw UDP instead of Matter | Matter needs session-level encryption for every report, an acknowledgement (MRP) and an active-mode window with fast polling. A single UDP packet without a response costs a fraction of that. |
| Sleepy End Device without CSL | There is no downlink. CSL would only add periodic receive windows. |
| Packet in a single frame (33 B) | The old JSON format (~140 B) needed two 6LoWPAN fragments. |
| Poll period 236 s, no child supervision | The 30 s uplinks keep the child entry at the parent fresh. A lost parent shows up as failed uplinks. Fast polling is only used while a DNS response is expected. |
| OpenThread without the Zephyr IP stack | The application calls the OpenThread API directly. This saves RAM, code and threads. |
| Overlapping measurement | The VEML6030's 100 ms light integration runs in parallel with the MS8607 conversions. The VEML6030 is then put into shutdown. |
| No flash writes in normal operation | Only the Thread dataset (on join) and the collector address (when it changes) are stored. OpenThread writes its frame counters itself, at long intervals. |
| No logging, no UART | The release build has no console. Logs exist only in the debug build, via RTT. |
| DC/DC regulator, LFXO | Configured in the [board definition](../firmware/boards/hsm/sensortag/README.md). |

## Connection logic

The state machine is in [`app/src/main.c`](../firmware/app/src/main.c). The values shown are the defaults; all of them can be changed via Kconfig.

| State | Behavior | Exit |
|---|---|---|
| `joining` | Only without a dataset. Joiner attempts after 0 s, 60 s and 300 s. | Success → `attaching`. After 3 failed attempts **System OFF**; only the button wakes it up. |
| `attaching` | Thread enabled, no parent. OpenThread retries with its own backoff (up to 20 min). Nothing is measured or sent. | Parent found → `attached`. After 60 min → `backoff`. |
| `backoff` | Radio off for 15 min, doubling each time up to 2 h. | Time elapsed or button → `attaching` |
| `attached` | Measure and send every 30 s. Resolve the collector address again after every attach and every 24 h; if that fails, retry with a backoff from 1 min to 1 h. | Parent lost → `attaching` |

Additional safeguards:

- **Watchdog:** 120 s timeout. The main loop feeds it at least every 60 s.
- **Repeated crashes:** After 3 consecutive watchdog or lockup resets, the firmware waits 15 min before the first radio activity, doubling each time up to 2 h. The counter lives in no-init RAM.
- **Power-on/brownout:** Afterwards, a 10 s pause before the first radio activity. On the nRF52, a brownout clears the RAM and cannot be distinguished from a normal power-on. A cell that collapses while transmitting therefore restarts at most every ~10 s.
- **Low battery:** There is no cut-off threshold. If a sensor delivers no valid value, its field is marked invalid and the rest is sent anyway. Home Assistant decides what "low battery" means.
- **I2C:** Every access is retried at most once. Each measurement uses at most two light integrations.

## Network

Requirements for the default mode (DNS-SD):

- The border router publishes a DNS/SRP service in the Thread Network Data and runs a discovery proxy. This is common from Thread 1.3 on (OpenThread Border Router, Apple, Google).
- The Home Assistant host has a routable IPv6 address (ULA or global) on the LAN the border router is also connected to. Link-local addresses are ignored. If the LAN has no IPv6 prefix, the OpenThread Border Router announces an on-link prefix itself.
- The Home Assistant host knows the route to the Thread network's OMR prefix. The border router distributes it via router advertisements, and HA OS accepts them.
- UDP port 4141 is reachable on the Home Assistant host.

The integration prefers ULA addresses over global ones, because global prefixes can change at the provider's discretion.

Verified with an OpenThread Border Router (ot-br-posix) and HA OS on separate hosts in the same LAN. A DNS-SD query issued on the border router itself (`ot-ctl dns browse …`) returns `NotFound` even though a sensor in the Thread network resolves the service correctly. Test the resolution from a Thread device, not from the border router.

## Background

The firmware replaces `samples/22_openthread_tag_sensors` from `sdk-hsm-sensortag` (NCS v2.3.0). There, the battery ran flat for these reasons:

- Without a dataset, a reboot and a new joiner scan followed every ~40 s, indefinitely.
- The quick-reboot counter erased a sector of the OpenThread settings and could thereby delete the dataset.
- The auto-ranging loop in the VEML6030 driver never terminated on I2C errors, and there was no watchdog.
- The LED blinked via PWM in every cycle.
