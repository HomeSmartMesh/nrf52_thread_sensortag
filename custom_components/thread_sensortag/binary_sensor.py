# SPDX-License-Identifier: Apache-2.0
"""Low battery binary sensor."""

from __future__ import annotations

from homeassistant.components.binary_sensor import (
    BinarySensorDeviceClass,
    BinarySensorEntity,
    BinarySensorEntityDescription,
)
from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import domain_data
from .const import CONF_DEVICE_ID
from .entity import SensorTagEntity
from .protocol import battery_percent

LOW_BATTERY = BinarySensorEntityDescription(
    key="battery_low", device_class=BinarySensorDeviceClass.BATTERY
)


async def async_setup_entry(
    hass: HomeAssistant, entry: ConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    state = domain_data(hass).device(entry.data[CONF_DEVICE_ID])
    async_add_entities([LowBatterySensor(entry, state, LOW_BATTERY)])


class LowBatterySensor(SensorTagEntity, BinarySensorEntity):
    """On when the battery is below the configured threshold (hub options)."""

    @property
    def is_on(self) -> bool | None:
        report = self._state.report
        if report is None or report.voltage is None:
            return None
        return battery_percent(report.voltage) < domain_data(self.hass).low_battery_percent
