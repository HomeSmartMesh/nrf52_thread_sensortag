# Board `sensortag/nrf52840`

Zephyr board definition (hardware model v2) for the Thread Sensor Tag with the Minew MS88SF2 module (nRF52840). Zephyr finds the board via [`zephyr/module.yml`](../../../../zephyr/module.yml) (`board_root: firmware`).

## Pin assignment

| Function | Pin | Devicetree |
|---|---|---|
| LED red / green / blue | P0.04 / P0.06 / P0.08, active-low | `led0` / `led1` / `led2` |
| Button | P1.09, pull-up, active-low | `sw0` |
| I2C SDA / SCL | P1.15 / P1.13 | `i2c0` (TWIM, 400 kHz) |
| MS8607 | I2C 0x76 (pressure/temperature), 0x40 (humidity) | – |
| VEML6030 | I2C 0x48 | – |
| UART TX / RX | P0.29 / P0.02 | `uart0`, disabled |
| Reset | P0.18 | `gpio-as-nreset` |

The sensors have no devicetree nodes. The application accesses them directly via `i2c0`. The VEML6030 interrupt pin (P0.31) is not used.

According to the bill of materials, an LTR-308 is fitted as the light sensor. The existing boards carry a VEML6030, and only that one is supported.

## Power-related settings

- DC/DC regulator enabled (`&reg1`, `NRF5X_REG_MODE_DCDC`).
- The module's 32 kHz crystal as clock source (Zephyr default, `CLOCK_CONTROL_NRF_K32SRC_XTAL`).
- `i2c0` with device runtime PM (`zephyr,pm-device-runtime-auto`) and a sleep pinctrl state. The TWIM is off between measurements.
- The button wakes the chip via GPIO SENSE (`sense-edge-mask` on `gpio1`) without permanently occupying a GPIOTE channel.
- UART, console and serial are disabled in the [defconfig](sensortag_nrf52840_defconfig).

## Supply voltage

`zephyr,user` → `io-channels = <&adc 0>`: SAADC channel 0 measures VDD internally (`NRF_SAADC_VDD`) with gain 1/6, internal reference, 12 bit and 2× oversampling. No voltage divider is needed.

## Flash layout

| Partition | Address | Size | Content |
|---|---|---|---|
| `code_partition` | 0x00000 | 992 KB | application |
| `storage_partition` | 0xF8000 | 32 KB | settings/NVS: Thread dataset, receiver address |

There is no bootloader and no OTA partition. The partition manager is not active; the layout from the devicetree applies.

## Programming

[`board.cmake`](board.cmake) provides the runners `nrfutil` (default), `jlink`, `pyocd` and `nrfjprog`.
