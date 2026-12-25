# SPDX-License-Identifier: Apache-2.0
"""Constants for the Thread Sensor Tag integration."""

from __future__ import annotations

from .protocol import DEFAULT_PORT, SERVICE_TYPE

DOMAIN = "thread_sensortag"

CONF_DEVICE_ID = "device_id"
CONF_PORT = "port"
CONF_OFFLINE_INTERVALS = "offline_intervals"
CONF_LOW_BATTERY = "low_battery_percent"

DEFAULT_OFFLINE_INTERVALS = 5
DEFAULT_LOW_BATTERY = 20
DEFAULT_INTERVAL = 30  # s, used for legacy packets without interval field

HUB_UNIQUE_ID = "hub"

__all__ = [
    "CONF_DEVICE_ID",
    "CONF_LOW_BATTERY",
    "CONF_OFFLINE_INTERVALS",
    "CONF_PORT",
    "DEFAULT_INTERVAL",
    "DEFAULT_LOW_BATTERY",
    "DEFAULT_OFFLINE_INTERVALS",
    "DEFAULT_PORT",
    "DOMAIN",
    "HUB_UNIQUE_ID",
    "SERVICE_TYPE",
]
