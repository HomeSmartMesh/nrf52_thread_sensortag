# SPDX-License-Identifier: Apache-2.0
"""Decoder for the Thread Sensor Tag UDP report protocol.

Pure Python without Home Assistant imports, so it can be used by the
integration, by ``tools/udp_listen.py`` and by the tests. The format is
specified in ``PROTOCOL.md`` at the repository root.
"""

from __future__ import annotations

import json
import struct
from dataclasses import dataclass, field
from enum import IntEnum, IntFlag

MAGIC = b"ST"
VERSION = 1
DEFAULT_PORT = 4141
SERVICE_TYPE = "_sensortag._udp.local."

# magic, version, flags, seq, dev_id_lo, dev_id_hi, temperature, humidity,
# pressure, light, vbat, rssi, tx_errors, reset_reason, interval
_V1 = struct.Struct("<2sBBHIIhHIIHbBBH")
V1_SIZE = _V1.size  # 33

RSSI_UNKNOWN = 127


class Flags(IntFlag):
    TEMPERATURE = 0x01
    HUMIDITY = 0x02
    PRESSURE = 0x04
    LIGHT = 0x08
    VBAT = 0x10
    BUTTON = 0x20
    FIRST_AFTER_RESET = 0x40


class ResetReason(IntEnum):
    POWER_ON = 0
    PIN = 1
    WATCHDOG = 2
    SOFT = 3
    LOCKUP = 4
    WAKEUP = 5
    DEBUG = 6
    UNKNOWN = 255

    @classmethod
    def parse(cls, value: int) -> "ResetReason":
        try:
            return cls(value)
        except ValueError:
            return cls.UNKNOWN


class DecodeError(ValueError):
    """Raised for packets that are not valid sensor tag reports."""


@dataclass(frozen=True)
class Report:
    """One decoded report. Measurement fields are ``None`` when invalid."""

    device_id: str
    seq: int | None
    temperature: float | None = None  # °C
    humidity: float | None = None  # %rH
    pressure: float | None = None  # hPa
    light: float | None = None  # lx
    voltage: float | None = None  # V
    rssi: int | None = None  # dBm
    tx_errors: int | None = None
    reset_reason: ResetReason | None = None
    interval: int | None = None  # s
    button: bool = False
    first_after_reset: bool = False
    legacy: bool = False
    extra: dict = field(default_factory=dict)


def device_id_from_ficr(lo: int, hi: int) -> str:
    """Device id string, identical to the UID of the old firmware."""
    return f"{lo:08X}{hi:08X}"


def decode(data: bytes, *, allow_legacy: bool = True) -> Report:
    """Decode a received datagram. Raises :class:`DecodeError`."""
    if data[:2] == MAGIC:
        return _decode_v1(data)
    if allow_legacy:
        return _decode_legacy(data)
    raise DecodeError("not a sensor tag packet")


def _decode_v1(data: bytes) -> Report:
    if len(data) < V1_SIZE:
        raise DecodeError(f"packet too short: {len(data)} < {V1_SIZE}")
    (
        _magic,
        version,
        flags,
        seq,
        id_lo,
        id_hi,
        temperature,
        humidity,
        pressure,
        light,
        vbat,
        rssi,
        tx_errors,
        reset_reason,
        interval,
    ) = _V1.unpack_from(data)
    if version < 1:
        raise DecodeError(f"unsupported version {version}")
    f = Flags(flags & 0x7F)

    def valid(bit: Flags, value: float) -> float | None:
        return value if bit in f else None

    return Report(
        device_id=device_id_from_ficr(id_lo, id_hi),
        seq=seq,
        temperature=valid(Flags.TEMPERATURE, temperature / 100),
        humidity=valid(Flags.HUMIDITY, humidity / 100),
        pressure=valid(Flags.PRESSURE, pressure / 100),
        light=valid(Flags.LIGHT, light / 100),
        voltage=valid(Flags.VBAT, vbat / 1000),
        rssi=None if rssi == RSSI_UNKNOWN else rssi,
        tx_errors=tx_errors,
        reset_reason=ResetReason.parse(reset_reason),
        interval=interval or None,
        button=Flags.BUTTON in f,
        first_after_reset=Flags.FIRST_AFTER_RESET in f,
    )


def _decode_legacy(data: bytes) -> Report:
    """Old firmware: ``thread_tags/<uid>{"alive":..,"voltage":..,...}``."""
    try:
        text = data.decode("utf-8").strip()
        prefix, brace, rest = text.partition("{")
        if not brace or "/" not in prefix:
            raise DecodeError("no legacy prefix")
        uid = prefix.split("/", 1)[1].strip()
        values = json.loads(brace + rest)
    except (UnicodeDecodeError, json.JSONDecodeError) as err:
        raise DecodeError(f"invalid legacy packet: {err}") from err
    if not uid or not isinstance(values, dict):
        raise DecodeError("invalid legacy packet")

    def num(key: str) -> float | None:
        value = values.get(key)
        return float(value) if isinstance(value, (int, float)) else None

    alive = values.get("alive")
    return Report(
        device_id=uid.upper(),
        seq=int(alive) & 0xFFFF if isinstance(alive, int) else None,
        temperature=num("temperature"),
        humidity=num("humidity"),
        pressure=num("pressure"),  # old firmware already sends hPa
        light=num("light"),
        voltage=num("voltage"),
        legacy=True,
    )


def encode_v1(
    *,
    seq: int,
    dev_id_lo: int,
    dev_id_hi: int,
    temperature: float | None = None,
    humidity: float | None = None,
    pressure_pa: int | None = None,
    light: float | None = None,
    vbat_mv: int | None = None,
    rssi: int | None = None,
    tx_errors: int = 0,
    reset_reason: int = ResetReason.POWER_ON,
    interval: int = 30,
    button: bool = False,
    first_after_reset: bool = False,
) -> bytes:
    """Encode a v1 packet (reference implementation for tests and tools)."""
    flags = Flags(0)
    if temperature is not None:
        flags |= Flags.TEMPERATURE
    if humidity is not None:
        flags |= Flags.HUMIDITY
    if pressure_pa is not None:
        flags |= Flags.PRESSURE
    if light is not None:
        flags |= Flags.LIGHT
    if vbat_mv is not None:
        flags |= Flags.VBAT
    if button:
        flags |= Flags.BUTTON
    if first_after_reset:
        flags |= Flags.FIRST_AFTER_RESET
    return _V1.pack(
        MAGIC,
        VERSION,
        int(flags),
        seq & 0xFFFF,
        dev_id_lo,
        dev_id_hi,
        round(temperature * 100) if temperature is not None else 0,
        round(humidity * 100) if humidity is not None else 0,
        pressure_pa or 0,
        round(light * 100) if light is not None else 0,
        vbat_mv or 0,
        RSSI_UNKNOWN if rssi is None else rssi,
        min(tx_errors, 255),
        reset_reason,
        interval,
    )


# Approximate CR2032 discharge curve under light pulsed load (mV -> %).
_CR2032_CURVE = (
    (3000, 100),
    (2900, 80),
    (2800, 60),
    (2700, 40),
    (2600, 25),
    (2500, 15),
    (2400, 8),
    (2200, 3),
    (2000, 0),
)


def battery_percent(voltage: float) -> int:
    """Rough state of charge of a CR2032 from the loaded cell voltage."""
    mv = voltage * 1000
    if mv >= _CR2032_CURVE[0][0]:
        return 100
    for (hi_mv, hi_pct), (lo_mv, lo_pct) in zip(_CR2032_CURVE, _CR2032_CURVE[1:]):
        if mv >= lo_mv:
            return round(lo_pct + (hi_pct - lo_pct) * (mv - lo_mv) / (hi_mv - lo_mv))
    return 0
