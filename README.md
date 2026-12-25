# Thread Sensor Tag

A small, battery-powered sensor (nRF52840, CR2032) that reports temperature, humidity, air pressure and illuminance to Home Assistant over Thread every 30 s. The design goal is minimal power consumption.

This repository contains everything needed to build one: the PCB and enclosure, the firmware, the Home Assistant integration and the tooling.

## Overview

- **Low power:** Thread Sleepy End Device, a single 33-byte UDP packet per measurement, no downlink, no flash writes in normal operation.
- **Robust:** Every radio activity is time-limited. Join, reattach and restarts use backoff, there are no reboot loops, and a watchdog catches hangs.
- **Self-discovering:** The sensor finds Home Assistant via DNS-SD through the border router's discovery proxy. Home Assistant and the border router can run on different hosts.
- **No MQTT:** The Home Assistant integration receives the packets directly, discovers new sensors automatically and creates their entities.

## Components

| Component | Path | Documentation |
|---|---|---|
| PCB (KiCad), manufacturing data, KiBot | [`hardware/`](hardware/) | [hardware/README.md](hardware/README.md) |
| Enclosure (STL) | [`enclosure/`](enclosure/) | [hardware/README.md](hardware/README.md#enclosure) |
| Firmware (Zephyr / nRF Connect SDK) | [`firmware/app/`](firmware/app/) | [firmware/app/README.md](firmware/app/README.md) |
| Board definition | [`firmware/boards/hsm/sensortag/`](firmware/boards/hsm/sensortag/) | [README](firmware/boards/hsm/sensortag/README.md) |
| Home Assistant integration | [`custom_components/thread_sensortag/`](custom_components/thread_sensortag/) | [README](custom_components/thread_sensortag/README.md) |
| Packet format | [`PROTOCOL.md`](PROTOCOL.md) | – |
| Tools (test receiver, PSKd readout) | [`tools/`](tools/) | [tools/README.md](tools/README.md) |
| Development environment (dev container, tests) | [`.devcontainer/`](.devcontainer/), [`tests/`](tests/) | [docs/development.md](docs/development.md) |

## Requirements

- Thread Sensor Tag and an SWD programmer (J-Link)
- Thread border router with a DNS-SD discovery proxy (Thread ≥ 1.3, e.g. OpenThread Border Router)
- Home Assistant ≥ 2025.1 with a routable IPv6 address, see [docs/architecture.md](docs/architecture.md#network)
- nRF Connect SDK v3.4.3 (toolchain via `nrfutil`) or Docker for the dev container

## Getting started

The repository contains the west manifest. Clone it as `sensortag` into an empty folder; the SDK is fetched **next to** it:

```sh
mkdir thread-sensortag && cd thread-sensortag
git clone https://github.com/HomeSmartMesh/nrf52_thread_sensortag.git sensortag
west init -l sensortag --mf firmware/west.yml
west update --narrow -o=--depth=1
```

Then:

1. Build and flash the firmware: [firmware/app/README.md](firmware/app/README.md#building)
2. Install the integration in Home Assistant: [integration](custom_components/thread_sensortag/README.md#installation)
3. Add the sensor to the Thread network: [commissioning](firmware/app/README.md#commissioning)

## Project structure

```text
.
├── hardware/                             KiCad project, component libraries, KiBot config, manufacturing data
├── enclosure/                            3D-printable enclosure (STL)
├── firmware/
│   ├── app/                              firmware application
│   ├── boards/hsm/sensortag/             Zephyr board (HWMv2)
│   └── west.yml                          west manifest (nRF Connect SDK v3.4.3)
├── custom_components/thread_sensortag/   Home Assistant integration (at the root for HACS)
├── tools/                                helper scripts
├── tests/                                pytest (protocol, integration)
├── docs/                                 architecture, development, power measurements
├── zephyr/module.yml                     makes the board visible to Zephyr
├── PROTOCOL.md                           UDP packet format v1
└── hacs.json                             HACS metadata
```

## Further documentation

- [docs/architecture.md](docs/architecture.md): system design, power design, connection logic, network
- [docs/development.md](docs/development.md): toolchain, dev container, tests
- [docs/power-measurements.md](docs/power-measurements.md): measured current consumption and battery life
- [PROTOCOL.md](PROTOCOL.md): packet format and test vectors

The firmware and the integration replace the firmware samples from `sdk-hsm-sensortag` and the `thread-sensor-tag-home-assistant-plugin` add-on (udp2mqtt). The previous state of this repository, including the original firmware samples, is available under the tag [`v1-legacy`](https://github.com/HomeSmartMesh/nrf52_thread_sensortag/tree/v1-legacy).

## Community

Background articles: <https://www.homesmartmesh.com/docs/microcontrollers/nrf52/thread_sensortag/>

Support, feedback and discussions: <https://github.com/orgs/HomeSmartMesh/discussions>

## License

Apache License 2.0, see [LICENSE](LICENSE). This covers the hardware design, the firmware, the Home Assistant integration and the tooling.
