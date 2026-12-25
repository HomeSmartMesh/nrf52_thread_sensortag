# SPDX-License-Identifier: Apache-2.0
"""Base entity for sensor tag devices."""

from __future__ import annotations

from homeassistant.config_entries import ConfigEntry
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.entity import Entity, EntityDescription

from . import DeviceState, domain_data
from .const import CONF_DEVICE_ID, DOMAIN


class SensorTagEntity(Entity):
    """Entity bound to one sensor tag; pushed by incoming reports."""

    _attr_has_entity_name = True
    _attr_should_poll = False

    def __init__(self, entry: ConfigEntry, state: DeviceState, description: EntityDescription) -> None:
        self.entity_description = description
        self._entry = entry
        self._state = state
        device_id = entry.data[CONF_DEVICE_ID]
        self._attr_unique_id = f"{device_id}_{description.key}"
        self._attr_device_info = DeviceInfo(
            identifiers={(DOMAIN, device_id)},
            name=entry.title,
            manufacturer="HomeSmartMesh",
            model="Thread Sensor Tag",
            serial_number=device_id,
        )

    @property
    def available(self) -> bool:
        return self._state.is_available(domain_data(self.hass).offline_intervals)

    async def async_added_to_hass(self) -> None:
        self.async_on_remove(self._state.add_listener(self.async_write_ha_state))
