# Development

## Workspace

The repository contains the west manifest ([`firmware/west.yml`](../firmware/west.yml)). It fetches the nRF Connect SDK v3.4.3 with a project list restricted to what is needed (Zephyr, OpenThread, hal_nordic, nrfxlib, mbedTLS/PSA and a few more). All SDK repositories live next to the repository in the west topdir:

```text
thread-sensortag/        west topdir
├── sensortag/           this repository (cloned under this name)
├── nrf/  zephyr/  modules/ ...
└── build/               build output (west build -d build/...)
```

## Native toolchain (Windows, Linux, macOS)

1. Install [nrfutil](https://www.nordicsemi.com/Products/Development-tools/nRF-Util), then the SDK toolchain:

   ```sh
   nrfutil install sdk-manager
   nrfutil sdk-manager toolchain install --ncs-version v3.4.3
   ```

   The legacy Python package that is also called `nrfutil` (version 6.x, `pip install nrfutil`) is a different tool and has no `sdk-manager`. If it comes first in `PATH`, call the new `nrfutil` by its full path.

2. Create the workspace as described in the [README](../README.md#getting-started). `west` is part of the toolchain, for example:

   ```sh
   nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 -- west init -l sensortag --mf firmware/west.yml
   nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 -- west update --narrow -o=--depth=1
   ```

3. Build, in the topdir:

   ```sh
   nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 -- west build -b sensortag/nrf52840 -d build/release sensortag/firmware/app
   ```

   Alternatively, open `nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 --terminal` and run the commands from [app/README.md](../firmware/app/README.md#building) in it.

**Important:** A globally set `ZEPHYR_BASE` environment variable pointing to another Zephyr copy makes `west init` fail or builds against the wrong sources. Remove it first (Bash: `env -u ZEPHYR_BASE …`, PowerShell: `Remove-Item Env:ZEPHYR_BASE`).

The first build takes a few minutes because OpenThread and mbedTLS are built from source.

Verified on Windows 11 with nrfutil 9.0.0: release build with about 281 KB flash (27 %) and 56 KB RAM (21 %), debug build with about 306 KB flash and 63 KB RAM.

## Dev container

> Not verified: the container has not been built yet.

[`.devcontainer/`](../.devcontainer/) uses Nordic's toolchain image `ghcr.io/nrfconnect/sdk-nrf-toolchain:v3.4.3`. The working copy is mounted at `/workdir/sensortag`. The SDK lives in a named Docker volume (`sensortag-ncs-v3.4.3`) under `/workdir` and therefore survives a container rebuild. On first start, [`post-create.sh`](../.devcontainer/post-create.sh) runs `west init`/`west update` and installs [`requirements-dev.txt`](../requirements-dev.txt).

Inside the container, build from `/workdir`:

```sh
cd /workdir
west build -b sensortag/nrf52840 -d build/release sensortag/firmware/app
```

The build output lives in the volume, not in the repository. Flashing and current measurements with the PPK2 run on the host, because USB access from Docker Desktop on Windows/macOS does not work out of the box. Copy the hex file out of the container with `docker cp`.

## Tests

### Protocol

[`tests/test_protocol.py`](../tests/test_protocol.py) checks `protocol.py` against the test vectors, which are read directly from [PROTOCOL.md](../PROTOCOL.md), as well as malformed packets, the legacy format and the battery curve. Python ≥ 3.10:

```sh
python -m venv .venv
.venv/bin/pip install -r requirements-dev.txt      # Windows: .venv\Scripts\pip
.venv/bin/python -m pytest
```

Status: 16 tests pass (Windows, Python 3.10).

### Home Assistant integration

> Not run yet.

[`tests/ha/`](../tests/ha/) tests setup, discovery, entity values, invalid fields, "low battery", availability and lost packets with `pytest-homeassistant-custom-component`. It requires Python ≥ 3.13. On Windows, the installation fails because of native dependencies (`lru-dict` needs a C compiler), so use Linux or WSL with Python 3.13:

```sh
python3.13 -m venv .venv-ha
.venv-ha/bin/pip install -r requirements-dev.txt -r tests/ha/requirements.txt
.venv-ha/bin/python -m pytest
```

If `pytest-homeassistant-custom-component` is not installed, `pytest` skips the `tests/ha/` folder automatically ([`tests/conftest.py`](../tests/conftest.py)).

## Changing the packet format

[PROTOCOL.md](../PROTOCOL.md) is the specification for both the firmware ([`app/src/report.c`](../firmware/app/src/report.c)) and the decoder ([`protocol.py`](../custom_components/thread_sensortag/protocol.py)). New fields are only appended. Every change must be applied to both sides and to the test vectors.
