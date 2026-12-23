#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Record the sensor's current with a Nordic Power Profiler Kit II (PPK2).

The PPK2 runs in source meter mode and powers the sensor through VOUT/GND.
It switches its output off when the serial connection closes, so the sensor
is powered only while this script runs.

Writes one CSV line per second: average, minimum and maximum current.
With --sweep, the supply voltage is stepped down (and optionally back up)
to find the voltage at which sensors or the radio stop working.
"""

import argparse
import sys
import time

try:
    from ppk2_api.ppk2_api import PPK2_API
except ImportError:
    sys.exit("ppk2-api missing: pip install ppk2-api")


def find_port():
    ports = PPK2_API.list_devices()
    if not ports:
        sys.exit("no PPK2 found")
    # list_devices() returns ports or (port, serial) tuples, depending on the version
    port = ports[0]
    return port[0] if isinstance(port, (tuple, list)) else port


def parse_sweep(text):
    start, stop, step, hold = (float(v) for v in text.split(":"))
    if step <= 0 or hold <= 0:
        raise argparse.ArgumentTypeError("step and hold must be positive")
    return start, stop, step, hold


def voltage_plan(args):
    """Return a list of (seconds from start, millivolts)."""
    if not args.sweep:
        return [(0.0, args.voltage)]
    start, stop, step, hold = args.sweep
    sign = -1 if stop < start else 1
    steps = []
    mv = start
    while (mv - stop) * sign <= 1e-6:
        steps.append(round(mv))
        mv += sign * step
    if args.back:
        steps += steps[-2::-1]
    plan = [(0.0, args.voltage)]
    t = args.settle
    for mv in steps:
        plan.append((t, mv))
        t += hold
    plan.append((t, None))  # end
    return plan


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("csv", help="output file")
    p.add_argument("--port", help="PPK2 serial port (default: first PPK2 found)")
    p.add_argument("--voltage", type=int, default=3000, help="supply voltage in mV (default 3000)")
    p.add_argument("--duration", type=float, default=120, help="recording time in s without --sweep (default 120)")
    p.add_argument("--sweep", type=parse_sweep, metavar="START:STOP:STEP:HOLD",
                   help="step the voltage from START to STOP mV in STEP mV, HOLD s per step")
    p.add_argument("--settle", type=float, default=120,
                   help="time at --voltage before the sweep starts, in s (default 120)")
    p.add_argument("--back", action="store_true", help="step back up to START after reaching STOP")
    args = p.parse_args()

    plan = voltage_plan(args)
    end = plan[-1][0] if args.sweep else args.duration

    ppk = PPK2_API(args.port or find_port(), timeout=1, write_timeout=1, exclusive=True)
    ppk.get_modifiers()
    ppk.use_source_meter()
    ppk.set_source_voltage(args.voltage)
    ppk.toggle_DUT_power("ON")
    ppk.start_measuring()

    t0 = time.time()
    last = t0
    mv = args.voltage
    nxt = 1
    buf = []
    total = 0.0
    count = 0
    try:
        with open(args.csv, "w") as f:
            f.write("t_s,supply_mV,avg_uA,min_uA,max_uA,samples\n")
            while time.time() - t0 < end:
                now = time.time()
                if nxt < len(plan) and now - t0 >= plan[nxt][0] and plan[nxt][1] is not None:
                    mv = plan[nxt][1]
                    ppk.set_source_voltage(mv)
                    print(f"{now - t0:7.0f} s  {mv} mV", flush=True)
                    nxt += 1
                raw = ppk.get_data()
                if raw:
                    samples, _ = ppk.get_samples(raw)
                    buf.extend(samples)
                if now - last >= 1.0 and buf:
                    f.write(f"{now - t0:.1f},{mv},{sum(buf) / len(buf):.3f},"
                            f"{min(buf):.3f},{max(buf):.3f},{len(buf)}\n")
                    f.flush()
                    total += sum(buf)
                    count += len(buf)
                    buf = []
                    last = now
                time.sleep(0.01)
    except KeyboardInterrupt:
        pass
    finally:
        ppk.stop_measuring()
        ppk.toggle_DUT_power("OFF")
    print(f"{time.time() - t0:.0f} s, average {total / max(count, 1):.2f} uA")


if __name__ == "__main__":
    main()
