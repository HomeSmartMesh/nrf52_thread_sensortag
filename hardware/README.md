# Hardware

KiCad 7 project of the Thread Sensor Tag PCB.

## Design

| Part | Function |
|---|---|
| Minew MS88SF2 | nRF52840 module with antenna and 32 kHz crystal |
| TE MS8607 (MS860702BA01-50) | pressure, temperature, humidity (I2C) |
| Vishay VEML6030 | ambient light (I2C). The schematic and BOM list an LTR-308ALS-01 instead; the boards that exist carry a VEML6030, which is the only one the firmware supports. |
| Panasonic EVQ-PUA02K | push button |
| Kingbright APHF1608LSEEQBDZGKC | RGB LED |
| BAT-HLD-001 | CR2032 holder |

Pin assignment and power-related settings are documented with the firmware's [board definition](../firmware/boards/hsm/sensortag/README.md).

## Files

| Path | Content |
|---|---|
| `nrf52-sensor-tag.kicad_pro`, `.kicad_sch`, `.kicad_pcb` | KiCad project, schematic and layout |
| `fp-lib-table`, `sym-lib-table`, `components/` | project-local footprint and symbol libraries (paths relative to `${KIPRJMOD}`) |
| `manufacturing/` | released manufacturing data: Gerber and drill files, interactive BOM (`bom/ibom.html`), schematic PDF, STEP model and the packaged v1.1/v1.2 releases |
| `project.kibot.yaml` | KiBot configuration |
| `nrf52-sensor-tag.pro`, `.rules`, `-cache.lib` | leftovers from the KiCad 5 version of the project |

The libraries for the BME280, MAX44009 and ISP1807 in `components/` belong to earlier board variants and are no longer used by the schematic.

## Manufacturing outputs (KiBot)

The [KiBot workflow](../.github/workflows/kibot.yml) runs on every push or pull request that changes `hardware/`. It generates Gerber and drill files, an interactive BOM, a CSV BOM, a schematic PDF, pick-and-place data, a STEP model and renders, and uploads them as the `Automatic_outputs` artifact.

To run it locally, use the same container image as the workflow and run KiBot inside this folder:

```sh
docker run --rm -v "$PWD:/project" -w /project ghcr.io/inti-cmnb/kicad7_auto_full:latest \
  kibot -b nrf52-sensor-tag.kicad_pcb
```

The outputs are written to `Generated/`, which is not tracked by git.

## Enclosure

[`../enclosure/`](../enclosure/) contains the two parts of a 3D-printable enclosure as STL files, top and bottom.
