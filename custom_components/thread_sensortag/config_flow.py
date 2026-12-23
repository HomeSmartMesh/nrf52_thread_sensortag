# SPDX-License-Identifier: Apache-2.0
"""Config flow: hub setup, discovered sensor tags, hub options."""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.config_entries import (
    ConfigEntry,
    ConfigFlow,
    ConfigFlowResult,
    OptionsFlow,
)
from homeassistant.const import CONF_NAME
from homeassistant.core import callback

from .const import (
    CONF_DEVICE_ID,
    CONF_LOW_BATTERY,
    CONF_OFFLINE_INTERVALS,
    CONF_PORT,
    DEFAULT_LOW_BATTERY,
    DEFAULT_OFFLINE_INTERVALS,
    DEFAULT_PORT,
    DOMAIN,
    HUB_UNIQUE_ID,
)

PORT_SCHEMA = vol.All(vol.Coerce(int), vol.Range(min=1, max=65535))


class ThreadSensorTagConfigFlow(ConfigFlow, domain=DOMAIN):
    """Handle a config flow."""

    VERSION = 1

    def __init__(self) -> None:
        self._device_id: str | None = None

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Set up the hub (UDP listener + mDNS announcement)."""
        await self.async_set_unique_id(HUB_UNIQUE_ID)
        self._abort_if_unique_id_configured()

        if user_input is not None:
            return self.async_create_entry(
                title="Thread Sensor Tag", data={CONF_PORT: user_input[CONF_PORT]}
            )
        return self.async_show_form(
            step_id="user",
            data_schema=vol.Schema({vol.Required(CONF_PORT, default=DEFAULT_PORT): PORT_SCHEMA}),
        )

    async def async_step_integration_discovery(
        self, discovery_info: dict[str, Any]
    ) -> ConfigFlowResult:
        """A report from an unknown sensor tag arrived."""
        self._device_id = discovery_info[CONF_DEVICE_ID]
        await self.async_set_unique_id(self._device_id)
        self._abort_if_unique_id_configured()
        self.context["title_placeholders"] = {"device_id": self._device_id}
        return await self.async_step_confirm()

    async def async_step_confirm(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        assert self._device_id is not None
        if user_input is not None:
            return self.async_create_entry(
                title=user_input[CONF_NAME], data={CONF_DEVICE_ID: self._device_id}
            )
        return self.async_show_form(
            step_id="confirm",
            data_schema=vol.Schema(
                {vol.Required(CONF_NAME, default=f"Sensor Tag {self._device_id[-4:]}"): str}
            ),
            description_placeholders={"device_id": self._device_id},
        )

    @staticmethod
    @callback
    def async_get_options_flow(config_entry: ConfigEntry) -> OptionsFlow:
        return HubOptionsFlow()

    @classmethod
    @callback
    def async_supports_options_flow(cls, config_entry: ConfigEntry) -> bool:
        return CONF_DEVICE_ID not in config_entry.data


class HubOptionsFlow(OptionsFlow):
    """Options of the hub entry."""

    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        if user_input is not None:
            return self.async_create_entry(data=user_input)

        entry = self.config_entry
        port = entry.options.get(CONF_PORT, entry.data.get(CONF_PORT, DEFAULT_PORT))
        schema = vol.Schema(
            {
                vol.Required(CONF_PORT, default=port): PORT_SCHEMA,
                vol.Required(
                    CONF_OFFLINE_INTERVALS,
                    default=entry.options.get(CONF_OFFLINE_INTERVALS, DEFAULT_OFFLINE_INTERVALS),
                ): vol.All(vol.Coerce(int), vol.Range(min=2, max=100)),
                vol.Required(
                    CONF_LOW_BATTERY,
                    default=entry.options.get(CONF_LOW_BATTERY, DEFAULT_LOW_BATTERY),
                ): vol.All(vol.Coerce(int), vol.Range(min=1, max=99)),
            }
        )
        return self.async_show_form(step_id="init", data_schema=schema)
