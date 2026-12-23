#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Receive and decode Thread Sensor Tag reports (test collector).

Usage:
  python tools/udp_listen.py [--port 4141] [--advertise] [--raw]

--advertise announces _sensortag._udp via mDNS (needs `pip install zeroconf`),
so sensors in DNS-SD mode find this host instead of Home Assistant.
"""

from __future__ import annotations

import argparse
import importlib.util
import ipaddress
import pathlib
import socket
import sys
from datetime import datetime

ROOT = pathlib.Path(__file__).resolve().parents[1]
_spec = importlib.util.spec_from_file_location(
    "sensortag_protocol", ROOT / "custom_components" / "thread_sensortag" / "protocol.py"
)
protocol = importlib.util.module_from_spec(_spec)
sys.modules["sensortag_protocol"] = protocol
_spec.loader.exec_module(protocol)


def local_ipv6_addresses() -> list[str]:
    """Routable IPv6 addresses of this host (best effort, no extra deps)."""
    found = set()
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET6):
            found.add(info[4][0].split("%")[0])
    except socket.gaierror:
        pass
    try:  # address used for the default route
        with socket.socket(socket.AF_INET6, socket.SOCK_DGRAM) as s:
            s.connect(("2001:db8::1", 9))
            found.add(s.getsockname()[0])
    except OSError:
        pass
    result = []
    for a in found:
        ip = ipaddress.IPv6Address(a)
        if not (ip.is_link_local or ip.is_loopback or ip.is_multicast or ip.is_unspecified):
            result.append(str(ip))
    return sorted(result)


def advertise(port: int):
    from zeroconf import ServiceInfo, Zeroconf, IPVersion

    addresses = local_ipv6_addresses()
    if not addresses:
        sys.exit("no routable IPv6 address found on this host, cannot advertise")
    zc = Zeroconf(ip_version=IPVersion.All)
    info = ServiceInfo(
        protocol.SERVICE_TYPE,
        f"udp_listen {socket.gethostname()}.{protocol.SERVICE_TYPE}",
        port=port,
        parsed_addresses=addresses,
        properties={"v": "1"},
    )
    zc.register_service(info, allow_name_change=True)
    print(f"advertising {protocol.SERVICE_TYPE} port {port} at {', '.join(addresses)}")
    return zc, info


def fmt(value, unit, digits=2):
    return "-" if value is None else f"{value:.{digits}f} {unit}"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", type=int, default=protocol.DEFAULT_PORT)
    parser.add_argument("--advertise", action="store_true", help="announce _sensortag._udp via mDNS")
    parser.add_argument("--raw", action="store_true", help="also print the packet as hex")
    args = parser.parse_args()

    sock = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
    try:
        sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
    except OSError:
        pass
    sock.bind(("::", args.port))
    print(f"listening on UDP [::]:{args.port}")

    zc = advertise(args.port) if args.advertise else None
    try:
        while True:
            data, addr = sock.recvfrom(1024)
            stamp = datetime.now().strftime("%H:%M:%S")
            try:
                r = protocol.decode(data)
            except protocol.DecodeError as err:
                print(f"{stamp} [{addr[0]}] invalid packet ({err}): {data[:40]!r}")
                continue
            line = (
                f"{stamp} {r.device_id} seq={r.seq} "
                f"T={fmt(r.temperature, 'C')} RH={fmt(r.humidity, '%')} "
                f"p={fmt(r.pressure, 'hPa')} L={fmt(r.light, 'lx')} "
                f"V={fmt(r.voltage, 'V', 3)} rssi={r.rssi} txerr={r.tx_errors} "
                f"reset={r.reset_reason.name.lower() if r.reset_reason is not None else '-'}"
                f"{' BUTTON' if r.button else ''}{' FIRST' if r.first_after_reset else ''}"
                f"{' LEGACY' if r.legacy else ''} from [{addr[0]}]"
            )
            print(line)
            if args.raw:
                print("   ", data.hex(" "))
    except KeyboardInterrupt:
        pass
    finally:
        if zc:
            zc[0].unregister_service(zc[1])
            zc[0].close()


if __name__ == "__main__":
    main()
