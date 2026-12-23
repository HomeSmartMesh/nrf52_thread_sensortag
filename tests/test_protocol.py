# SPDX-License-Identifier: Apache-2.0
"""Decoder tests against the test vectors in PROTOCOL.md."""

import re

import pytest

from conftest import ROOT, load_protocol

p = load_protocol()


def vector(name: str) -> bytes:
    """Hex dump that follows the heading '### Vector <name>' in PROTOCOL.md."""
    text = (ROOT / "PROTOCOL.md").read_text(encoding="utf-8")
    match = re.search(rf"### Vector {name}\b.*?```\n(.*?)```", text, re.S)
    assert match, f"vector {name} not found"
    return bytes.fromhex(match.group(1))


def test_vector_a_matches_encoder():
    assert vector("A") == p.encode_v1(
        seq=42, dev_id_lo=0x12345678, dev_id_hi=0x9ABCDEF0, temperature=21.37,
        humidity=45.67, pressure_pa=101325, light=123.45, vbat_mv=2987, rssi=-67,
    )


def test_vector_a_decodes():
    r = p.decode(vector("A"))
    assert r.device_id == "123456789ABCDEF0"
    assert r.seq == 42
    assert r.temperature == pytest.approx(21.37)
    assert r.humidity == pytest.approx(45.67)
    assert r.pressure == pytest.approx(1013.25)
    assert r.light == pytest.approx(123.45)
    assert r.voltage == pytest.approx(2.987)
    assert r.rssi == -67
    assert r.reset_reason is p.ResetReason.POWER_ON
    assert r.interval == 30
    assert not r.button and not r.first_after_reset and not r.legacy


def test_vector_b_invalid_light_and_flags():
    r = p.decode(vector("B"))
    assert r.light is None
    assert r.temperature == pytest.approx(-5.5)
    assert r.button and r.first_after_reset
    assert r.reset_reason is p.ResetReason.WATCHDOG


def test_size_and_trailing_bytes():
    data = vector("A")
    assert len(data) == p.V1_SIZE == 33
    assert p.decode(data + b"\x00\x01").seq == 42  # future fields are ignored
    with pytest.raises(p.DecodeError):
        p.decode(data[:-1])


def test_unknown_rssi_and_reset_reason():
    data = bytearray(p.encode_v1(seq=1, dev_id_lo=1, dev_id_hi=2, reset_reason=200))
    r = p.decode(bytes(data))
    assert r.rssi is None
    assert r.reset_reason is p.ResetReason.UNKNOWN
    assert r.temperature is None and r.voltage is None


def test_legacy_text_packet():
    pkt = (b'thread_tags/1A2B3C4D5E6F7788{"alive":8589,"voltage":3.245,"light":2266.726,'
           b'"temperature":-0.56,"humidity":59.12,"pressure":1027.39}\n')
    r = p.decode(pkt)
    assert r.legacy
    assert r.device_id == "1A2B3C4D5E6F7788"
    assert r.pressure == pytest.approx(1027.39)
    assert r.temperature == pytest.approx(-0.56)
    with pytest.raises(p.DecodeError):
        p.decode(pkt, allow_legacy=False)


@pytest.mark.parametrize("garbage", [b"", b"hello", b"x/y{not json", b"\xff\xfe"])
def test_garbage_raises(garbage):
    with pytest.raises(p.DecodeError):
        p.decode(garbage)


@pytest.mark.parametrize(
    ("volts", "percent"), [(3.1, 100), (3.0, 100), (2.95, 90), (2.6, 25), (2.0, 0), (1.5, 0)]
)
def test_battery_percent(volts, percent):
    assert p.battery_percent(volts) == percent
