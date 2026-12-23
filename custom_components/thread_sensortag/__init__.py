# SPDX-License-Identifier: Apache-2.0
"""Thread Sensor Tag integration.

Two kinds of config entries:

* the hub entry (one per installation) owns the UDP listener and announces
  the ``_sensortag._udp`` service via mDNS, so sensors can find it through
  the Thread Border Router's DNS-SD discovery proxy;
* one entry per sensor tag, created from a discovery flow when an unknown
  device sends its first report.
"""

from __future__ import annotations

import asyncio
import ipaddress
import logging
import socket
from collections.abc import Callable
from dataclasses import dataclass, field
from datetime import datetime, timedelta

from homeassistant.config_entries import SOURCE_INTEGRATION_DISCOVERY, ConfigEntry
from homeassistant.const import Platform
from homeassistant.core import CALLBACK_TYPE, HomeAssistant, callback
from homeassistant.helpers import discovery_flow
from homeassistant.helpers.event import async_track_time_interval
from homeassistant.util import dt as dt_util

from .const import (
    CONF_DEVICE_ID,
    CONF_LOW_BATTERY,
    CONF_OFFLINE_INTERVALS,
    CONF_PORT,
    DEFAULT_INTERVAL,
    DEFAULT_LOW_BATTERY,
    DEFAULT_OFFLINE_INTERVALS,
    DEFAULT_PORT,
    DOMAIN,
    HUB_UNIQUE_ID,
    SERVICE_TYPE,
)
from .protocol import DecodeError, Report, decode

_LOGGER = logging.getLogger(__name__)

PLATFORMS = [Platform.BINARY_SENSOR, Platform.SENSOR]
AVAILABILITY_CHECK = timedelta(seconds=30)


@dataclass
class DeviceState:
    """Runtime state of one sensor tag, shared by its entities."""

    device_id: str
    report: Report | None = None
    last_seen: datetime | None = None
    lost_packets: int = 0
    _listeners: list[Callable[[], None]] = field(default_factory=list)

    def update(self, report: Report) -> None:
        prev = self.report
        if (
            prev is not None
            and prev.seq is not None
            and report.seq is not None
            and not report.first_after_reset
        ):
            gap = (report.seq - prev.seq) & 0xFFFF
            if 1 < gap < 0x8000:
                self.lost_packets += gap - 1
        self.report = report
        self.last_seen = dt_util.utcnow()
        self.notify()

    def is_available(self, offline_intervals: int) -> bool:
        if self.last_seen is None or self.report is None:
            return False
        interval = self.report.interval or DEFAULT_INTERVAL
        timeout = timedelta(seconds=interval * offline_intervals)
        return dt_util.utcnow() - self.last_seen < timeout

    @callback
    def add_listener(self, listener: Callable[[], None]) -> CALLBACK_TYPE:
        self._listeners.append(listener)

        def remove() -> None:
            self._listeners.remove(listener)

        return remove

    @callback
    def notify(self) -> None:
        for listener in list(self._listeners):
            listener()


@dataclass
class DomainData:
    """Shared data in ``hass.data[DOMAIN]``."""

    devices: dict[str, DeviceState] = field(default_factory=dict)
    discovered: set[str] = field(default_factory=set)
    offline_intervals: int = DEFAULT_OFFLINE_INTERVALS
    low_battery_percent: int = DEFAULT_LOW_BATTERY

    def device(self, device_id: str) -> DeviceState:
        if device_id not in self.devices:
            self.devices[device_id] = DeviceState(device_id)
        return self.devices[device_id]


def domain_data(hass: HomeAssistant) -> DomainData:
    return hass.data.setdefault(DOMAIN, DomainData())


def is_hub_entry(entry: ConfigEntry) -> bool:
    return CONF_DEVICE_ID not in entry.data


# --------------------------------------------------------------------- UDP


class _ReportProtocol(asyncio.DatagramProtocol):
    def __init__(self, hass: HomeAssistant) -> None:
        self._hass = hass

    def datagram_received(self, data: bytes, addr: tuple) -> None:
        try:
            report = decode(data)
        except DecodeError as err:
            _LOGGER.debug("Ignoring packet from %s: %s", addr[0], err)
            return
        _handle_report(self._hass, report, addr[0])

    def error_received(self, exc: Exception) -> None:
        _LOGGER.debug("UDP error: %s", exc)


@callback
def _handle_report(hass: HomeAssistant, report: Report, source: str) -> None:
    data = domain_data(hass)
    known = {
        entry.unique_id
        for entry in hass.config_entries.async_entries(DOMAIN, include_ignore=True)
        if entry.unique_id != HUB_UNIQUE_ID
    }
    if report.device_id in known:
        data.device(report.device_id).update(report)
        return
    if report.device_id not in data.discovered:
        data.discovered.add(report.device_id)
        _LOGGER.info("Discovered sensor tag %s at %s", report.device_id, source)
        discovery_flow.async_create_flow(
            hass,
            DOMAIN,
            context={"source": SOURCE_INTEGRATION_DISCOVERY},
            data={CONF_DEVICE_ID: report.device_id, "legacy": report.legacy},
        )
    # Keep the latest report so the entities start with values.
    data.device(report.device_id).update(report)


def _open_socket(port: int) -> socket.socket:
    sock = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
    try:
        sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
    except OSError:
        pass  # dual stack not available, IPv6 only is fine
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("::", port))
    sock.setblocking(False)
    return sock


async def _start_listener(hass: HomeAssistant, port: int) -> asyncio.DatagramTransport:
    sock = await hass.async_add_executor_job(_open_socket, port)
    transport, _ = await hass.loop.create_datagram_endpoint(
        lambda: _ReportProtocol(hass), sock=sock
    )
    return transport


# ----------------------------------------------------------------- mDNS


async def _host_ipv6_addresses(hass: HomeAssistant) -> list[str]:
    from homeassistant.components import network

    addresses: list[str] = []
    for adapter in await network.async_get_adapters(hass):
        if not adapter["enabled"]:
            continue
        for ip in adapter["ipv6"]:
            addr = ipaddress.IPv6Address(ip["address"])
            if not (addr.is_link_local or addr.is_loopback or addr.is_multicast):
                addresses.append(str(addr))
    return addresses


async def _register_service(hass: HomeAssistant, port: int):
    from homeassistant.components import zeroconf
    from zeroconf.asyncio import AsyncServiceInfo

    addresses = await _host_ipv6_addresses(hass)
    if not addresses:
        _LOGGER.warning(
            "Home Assistant host has no routable IPv6 address; sensor tags using "
            "DNS-SD will not find it (see README, network requirements)"
        )
        return None

    name = (hass.config.location_name or "Home Assistant").replace(".", " ")
    info = AsyncServiceInfo(
        SERVICE_TYPE,
        f"{name}.{SERVICE_TYPE}",
        port=port,
        parsed_addresses=addresses,
        properties={"v": "1"},
    )
    aiozc = await zeroconf.async_get_async_instance(hass)
    await aiozc.async_register_service(info, allow_name_change=True)
    _LOGGER.info("Announced %s on port %s with %s", SERVICE_TYPE, port, addresses)
    return aiozc, info


# ------------------------------------------------------------- entry setup


async def async_setup_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    data = domain_data(hass)

    if is_hub_entry(entry):
        return await _async_setup_hub(hass, entry, data)

    data.device(entry.data[CONF_DEVICE_ID])
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    return True


async def _async_setup_hub(hass: HomeAssistant, entry: ConfigEntry, data: DomainData) -> bool:
    port = entry.options.get(CONF_PORT, entry.data.get(CONF_PORT, DEFAULT_PORT))
    data.offline_intervals = entry.options.get(CONF_OFFLINE_INTERVALS, DEFAULT_OFFLINE_INTERVALS)
    data.low_battery_percent = entry.options.get(CONF_LOW_BATTERY, DEFAULT_LOW_BATTERY)

    try:
        transport = await _start_listener(hass, port)
    except OSError as err:
        _LOGGER.error("Cannot listen on UDP port %s: %s", port, err)
        return False
    entry.async_on_unload(transport.close)

    registration = await _register_service(hass, port)
    if registration is not None:
        aiozc, info = registration

        async def _unregister() -> None:
            await aiozc.async_unregister_service(info)

        # HA calls the callback and schedules the returned coroutine itself.
        entry.async_on_unload(_unregister)

    @callback
    def _check_availability(_now: datetime) -> None:
        for device in data.devices.values():
            device.notify()

    entry.async_on_unload(
        async_track_time_interval(hass, _check_availability, AVAILABILITY_CHECK)
    )
    entry.async_on_unload(entry.add_update_listener(_async_reload))
    return True


async def _async_reload(hass: HomeAssistant, entry: ConfigEntry) -> None:
    await hass.config_entries.async_reload(entry.entry_id)
    # Thresholds changed: refresh the device entities as well.
    for device in domain_data(hass).devices.values():
        device.notify()


async def async_unload_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    if is_hub_entry(entry):
        return True
    return await hass.config_entries.async_unload_platforms(entry, PLATFORMS)


async def async_remove_entry(hass: HomeAssistant, entry: ConfigEntry) -> None:
    if not is_hub_entry(entry):
        data = domain_data(hass)
        data.devices.pop(entry.data[CONF_DEVICE_ID], None)
        data.discovered.discard(entry.data[CONF_DEVICE_ID])
