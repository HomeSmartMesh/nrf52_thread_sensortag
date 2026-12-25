# SPDX-License-Identifier: Apache-2.0
"""Config flow, discovery and entities of the thread_sensortag integration."""

from datetime import timedelta

from homeassistant import config_entries
from homeassistant.const import STATE_UNAVAILABLE, STATE_UNKNOWN
from homeassistant.core import HomeAssistant
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.util import dt as dt_util
from pytest_homeassistant_custom_component.common import MockConfigEntry, async_fire_time_changed

from custom_components.thread_sensortag import _handle_report
from custom_components.thread_sensortag.const import (
    CONF_DEVICE_ID,
    CONF_PORT,
    DOMAIN,
    HUB_UNIQUE_ID,
)
from custom_components.thread_sensortag.protocol import decode, encode_v1

DEVICE_ID = "123456789ABCDEF0"


def report(**overrides):
    values = dict(
        seq=1, dev_id_lo=0x12345678, dev_id_hi=0x9ABCDEF0, temperature=21.37, humidity=45.67,
        pressure_pa=101325, light=123.45, vbat_mv=2987, rssi=-67,
    )
    values.update(overrides)
    return decode(encode_v1(**values))


async def setup_hub(hass: HomeAssistant) -> MockConfigEntry:
    hub = MockConfigEntry(domain=DOMAIN, unique_id=HUB_UNIQUE_ID, data={CONF_PORT: 4141})
    hub.add_to_hass(hass)
    assert await hass.config_entries.async_setup(hub.entry_id)
    await hass.async_block_till_done()
    return hub


async def add_device(hass: HomeAssistant) -> MockConfigEntry:
    entry = MockConfigEntry(
        domain=DOMAIN, unique_id=DEVICE_ID, title="Kitchen", data={CONF_DEVICE_ID: DEVICE_ID}
    )
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    return entry


async def test_user_flow_creates_single_hub(hass: HomeAssistant, mock_network) -> None:
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": config_entries.SOURCE_USER}
    )
    assert result["type"] is FlowResultType.FORM
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {CONF_PORT: 4141})
    assert result["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done()
    mock_network[0].assert_awaited_once()

    again = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": config_entries.SOURCE_USER}
    )
    assert again["type"] is FlowResultType.ABORT


async def test_unknown_device_starts_discovery(hass: HomeAssistant, mock_network) -> None:
    await setup_hub(hass)
    _handle_report(hass, report(), "fd00::1")
    _handle_report(hass, report(seq=2), "fd00::1")  # only one flow per device
    await hass.async_block_till_done()

    flows = hass.config_entries.flow.async_progress_by_handler(DOMAIN)
    assert len(flows) == 1
    assert flows[0]["context"]["unique_id"] == DEVICE_ID

    result = await hass.config_entries.flow.async_configure(flows[0]["flow_id"], {"name": "Kitchen"})
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert result["data"] == {CONF_DEVICE_ID: DEVICE_ID}
    await hass.async_block_till_done()

    # Values from the report seen before the device was added.
    assert hass.states.get("sensor.kitchen_temperature").state == "21.37"


async def test_entities_values_and_invalid_fields(hass: HomeAssistant, mock_network) -> None:
    await setup_hub(hass)
    await add_device(hass)

    _handle_report(hass, report(), "fd00::1")
    await hass.async_block_till_done()
    assert hass.states.get("sensor.kitchen_temperature").state == "21.37"
    assert hass.states.get("sensor.kitchen_humidity").state == "45.67"
    assert hass.states.get("sensor.kitchen_atmospheric_pressure").state == "1013.25"
    assert hass.states.get("sensor.kitchen_illuminance").state == "123.45"
    assert hass.states.get("sensor.kitchen_battery").state == "97"
    assert hass.states.get("binary_sensor.kitchen_battery").state == "off"

    # Light sensor failed: unknown, never 0.
    _handle_report(hass, report(seq=2, light=None), "fd00::1")
    await hass.async_block_till_done()
    assert hass.states.get("sensor.kitchen_illuminance").state == STATE_UNKNOWN

    # Low battery.
    _handle_report(hass, report(seq=3, vbat_mv=2450), "fd00::1")
    await hass.async_block_till_done()
    assert hass.states.get("binary_sensor.kitchen_battery").state == "on"


async def test_unavailable_after_missed_reports(
    hass: HomeAssistant, mock_network, freezer
) -> None:
    await setup_hub(hass)
    await add_device(hass)
    _handle_report(hass, report(), "fd00::1")
    await hass.async_block_till_done()

    # 5 intervals of 30 s without a report.
    freezer.tick(timedelta(seconds=160))
    async_fire_time_changed(hass, dt_util.utcnow())
    await hass.async_block_till_done()
    assert hass.states.get("sensor.kitchen_temperature").state == STATE_UNAVAILABLE
    assert hass.states.get("sensor.kitchen_last_seen").state != STATE_UNAVAILABLE


async def test_lost_packets_counted(hass: HomeAssistant, mock_network) -> None:
    await setup_hub(hass)
    await add_device(hass)
    from custom_components.thread_sensortag import domain_data

    _handle_report(hass, report(seq=10), "fd00::1")
    _handle_report(hass, report(seq=14), "fd00::1")  # 11..13 lost
    _handle_report(hass, report(seq=0, first_after_reset=True), "fd00::1")  # reboot: no gap
    assert domain_data(hass).devices[DEVICE_ID].lost_packets == 3
