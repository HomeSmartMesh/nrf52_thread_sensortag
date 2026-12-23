# SPDX-License-Identifier: Apache-2.0
"""Sensor entities of a sensor tag."""

from __future__ import annotations

from collections.abc import Callable
from dataclasses import dataclass
from datetime import datetime
from typing import Any

from homeassistant.components.sensor import (
    SensorDeviceClass,
    SensorEntity,
    SensorEntityDescription,
    SensorStateClass,
)
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import (
    LIGHT_LUX,
    PERCENTAGE,
    SIGNAL_STRENGTH_DECIBELS_MILLIWATT,
    EntityCategory,
    UnitOfElectricPotential,
    UnitOfPressure,
    UnitOfTemperature,
)
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import DeviceState, domain_data
from .const import CONF_DEVICE_ID
from .entity import SensorTagEntity
from .protocol import ResetReason, battery_percent


@dataclass(frozen=True, kw_only=True)
class TagSensorDescription(SensorEntityDescription):
    value_fn: Callable[[DeviceState], Any]
    legacy: bool = True  # also provided by the old firmware


def _report(attr: str) -> Callable[[DeviceState], Any]:
    return lambda s: getattr(s.report, attr) if s.report else None


def _battery(state: DeviceState) -> int | None:
    if state.report is None or state.report.voltage is None:
        return None
    return battery_percent(state.report.voltage)


def _reset(state: DeviceState) -> str | None:
    if state.report is None or state.report.reset_reason is None:
        return None
    return state.report.reset_reason.name.lower()


SENSORS: tuple[TagSensorDescription, ...] = (
    TagSensorDescription(
        key="temperature",
        device_class=SensorDeviceClass.TEMPERATURE,
        state_class=SensorStateClass.MEASUREMENT,
        native_unit_of_measurement=UnitOfTemperature.CELSIUS,
        suggested_display_precision=1,
        value_fn=_report("temperature"),
    ),
    TagSensorDescription(
        key="humidity",
        device_class=SensorDeviceClass.HUMIDITY,
        state_class=SensorStateClass.MEASUREMENT,
        native_unit_of_measurement=PERCENTAGE,
        suggested_display_precision=1,
        value_fn=_report("humidity"),
    ),
    TagSensorDescription(
        key="pressure",
        device_class=SensorDeviceClass.ATMOSPHERIC_PRESSURE,
        state_class=SensorStateClass.MEASUREMENT,
        native_unit_of_measurement=UnitOfPressure.HPA,
        suggested_display_precision=1,
        value_fn=_report("pressure"),
    ),
    TagSensorDescription(
        key="illuminance",
        device_class=SensorDeviceClass.ILLUMINANCE,
        state_class=SensorStateClass.MEASUREMENT,
        native_unit_of_measurement=LIGHT_LUX,
        suggested_display_precision=0,
        value_fn=_report("light"),
    ),
    TagSensorDescription(
        key="battery",
        device_class=SensorDeviceClass.BATTERY,
        state_class=SensorStateClass.MEASUREMENT,
        native_unit_of_measurement=PERCENTAGE,
        value_fn=_battery,
    ),
    TagSensorDescription(
        key="voltage",
        translation_key="battery_voltage",
        device_class=SensorDeviceClass.VOLTAGE,
        state_class=SensorStateClass.MEASUREMENT,
        native_unit_of_measurement=UnitOfElectricPotential.VOLT,
        suggested_display_precision=3,
        entity_category=EntityCategory.DIAGNOSTIC,
        value_fn=_report("voltage"),
    ),
    TagSensorDescription(
        key="rssi",
        device_class=SensorDeviceClass.SIGNAL_STRENGTH,
        state_class=SensorStateClass.MEASUREMENT,
        native_unit_of_measurement=SIGNAL_STRENGTH_DECIBELS_MILLIWATT,
        entity_category=EntityCategory.DIAGNOSTIC,
        entity_registry_enabled_default=False,
        value_fn=_report("rssi"),
        legacy=False,
    ),
    TagSensorDescription(
        key="tx_errors",
        translation_key="tx_errors",
        state_class=SensorStateClass.TOTAL_INCREASING,
        entity_category=EntityCategory.DIAGNOSTIC,
        entity_registry_enabled_default=False,
        value_fn=_report("tx_errors"),
        legacy=False,
    ),
    TagSensorDescription(
        key="lost_packets",
        translation_key="lost_packets",
        state_class=SensorStateClass.TOTAL_INCREASING,
        entity_category=EntityCategory.DIAGNOSTIC,
        entity_registry_enabled_default=False,
        value_fn=lambda s: s.lost_packets,
    ),
    TagSensorDescription(
        key="reset_reason",
        translation_key="reset_reason",
        device_class=SensorDeviceClass.ENUM,
        options=[r.name.lower() for r in ResetReason],
        entity_category=EntityCategory.DIAGNOSTIC,
        value_fn=_reset,
        legacy=False,
    ),
    TagSensorDescription(
        key="last_seen",
        translation_key="last_seen",
        device_class=SensorDeviceClass.TIMESTAMP,
        entity_category=EntityCategory.DIAGNOSTIC,
        value_fn=lambda s: s.last_seen,
    ),
)


async def async_setup_entry(
    hass: HomeAssistant, entry: ConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    state = domain_data(hass).device(entry.data[CONF_DEVICE_ID])
    legacy = state.report.legacy if state.report else False
    async_add_entities(
        TagSensor(entry, state, description)
        for description in SENSORS
        if description.legacy or not legacy
    )


class TagSensor(SensorTagEntity, SensorEntity):
    entity_description: TagSensorDescription

    @property
    def native_value(self) -> float | int | str | datetime | None:
        return self.entity_description.value_fn(self._state)

    @property
    def available(self) -> bool:
        # last_seen stays visible while the device is offline.
        if self.entity_description.key == "last_seen":
            return self._state.last_seen is not None
        return super().available
