# Home Assistant integration `thread_sensortag`

Receives the UDP packets of Thread Sensor Tags directly in Home Assistant, without MQTT and without an add-on. New sensors are discovered automatically. It runs on HA OS, Container and Core and requires Home Assistant ≥ 2025.1.

> Tested with Home Assistant OS 18.5 on a Raspberry Pi 4 and an OpenThread Border Router (ot-br-posix) on a separate device: hub setup, mDNS announcement, DNS-SD resolution by the sensor, discovery and entities work. The automated tests (`tests/ha/`) have not been run yet, see [docs/development.md](../../docs/development.md#tests).

## How it works

- A **hub entry** opens a UDP socket on `[::]:4141` (IPv4 and IPv6) and announces itself via mDNS as `_sensortag._udp`. It announces the host's routable IPv6 addresses, not its link-local addresses. This is how the sensors find their destination.
- Every valid packet is matched to a device by its device ID. A packet from an unknown ID starts a discovery flow, and the sensor appears under **Settings → Devices & services → Discovered**.
- Every sensor gets its own config entry and a device with the device ID as its serial number.
- Packets that cannot be decoded are dropped and logged at debug level.

## Installation

**Via HACS:** In HACS → Custom repositories, add this repository with the type "Integration", install "Thread Sensor Tag" and restart Home Assistant.

**Manually:** Copy the `custom_components/thread_sensortag/` folder into Home Assistant's `config/custom_components/` directory and restart Home Assistant.

## Setup

1. **Settings → Devices & services → Add integration → Thread Sensor Tag**.
2. Accept the port (default 4141) and confirm. There is one hub per instance.
3. As soon as a sensor sends, click **Add** under "Discovered" and choose a name. The suggestion is "Sensor Tag" followed by the last four digits of the device ID.

An ignored sensor does not trigger a new discovery flow.

## Options (hub)

| Option | Default | Meaning |
|---|---|---|
| UDP port | 4141 | receive port. Changing it reloads the integration. |
| Unavailable after N missed reports | 5 | the device becomes `unavailable` if no packet arrived for N intervals (2–100) |
| Low battery below (%) | 20 | threshold for the low battery entity (1–99) |

The interval is taken from the packet; for legacy devices, 30 s applies. Availability is checked every 30 s.

## Entities

| Entity | Unit | Category | Note |
|---|---|---|---|
| Temperature | °C | measurement | |
| Humidity | % | measurement | |
| Pressure | hPa | measurement | |
| Illuminance | lx | measurement | |
| Battery | % | measurement | derived from a CR2032 discharge curve: 3.0 V = 100 %, 2.0 V = 0 % |
| Battery (low) | on/off | measurement | on when the battery percentage is below the threshold |
| Battery voltage | V | diagnostic | measured right after the previous transmission, i.e. under load |
| Signal strength | dBm | diagnostic | RSSI of the parent, disabled by default |
| Transmission errors | – | diagnostic | total from the packet, disabled by default |
| Lost reports | – | diagnostic | from gaps in the sequence number, disabled by default |
| Reset reason | enum | diagnostic | |
| Last seen | timestamp | diagnostic | stays available while the device is offline |

If the firmware has marked a value as invalid, for example because the sensor no longer responds at low battery, the entity shows `unknown` instead of a wrong value.

## Network

- The Home Assistant host needs a routable IPv6 address and a route into the Thread network. The requirements are listed in [docs/architecture.md](../../docs/architecture.md#network).
- UDP port 4141 must not be blocked by a firewall or used by another service.

## Migrating from the udp2mqtt add-on

The add-on from `thread-sensor-tag-home-assistant-plugin` also uses port 4141 and must be stopped first.

Old sensors running the previous firmware send text in the format `thread_tags/<uid>{...}` to `ff03::1`. The integration understands this format, but only receives such packets if Home Assistant listens in the same network segment as the border router and the border router forwards the multicast (not verified). For legacy devices, only temperature, humidity, pressure, illuminance, battery, voltage, lost reports and last seen are created. The new device ID is normally identical to the old UID, so the sensor is recognized as the same device after the firmware update. There is one exception: if either of the two `DEVICEID` words starts with a 0, the old UID differs, because the old firmware formatted it with `%04lX`, without leading zeros. The sensor then appears as a new device.

## Files

| File | Content |
|---|---|
| [`protocol.py`](protocol.py) | decoder/encoder without Home Assistant dependencies, also used by [`tools/udp_listen.py`](../../tools/udp_listen.py) |
| [`__init__.py`](__init__.py) | UDP reception, mDNS announcement, device state, discovery |
| [`config_flow.py`](config_flow.py) | hub setup, discovery confirmation, options |
| [`sensor.py`](sensor.py), [`binary_sensor.py`](binary_sensor.py), [`entity.py`](entity.py) | entities |
