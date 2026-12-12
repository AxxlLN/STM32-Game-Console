#!/usr/bin/env python3
"""Decode firmware XMB diagnostics and completed full-frame timing."""
import argparse
import struct
from pathlib import Path

LAYOUT = struct.Struct("<12IQ2IQ")
FIELDS = (
    "magic", "version", "size", "screen", "frames", "animated_frames", "intervals",
    "integrity", "min_cycles", "max_cycles", "catalog_count", "catalog_rejected", "sum_cycles",
    "navigation_intervals", "reserved", "navigation_sum_cycles",
)


def decode(payload, cpu_hz=480_000_000):
    if len(payload) != LAYOUT.size:
        raise ValueError(f"expected {LAYOUT.size} bytes")
    data = dict(zip(FIELDS, LAYOUT.unpack(payload)))
    if (data["magic"], data["version"], data["size"]) != (0x31424D58, 1, LAYOUT.size):
        raise ValueError("unsupported XMB record")
    flags = data["reserved"]
    pref_states = ("default", "loading", "dirty", "saving", "saved", "error", "no_card", "unknown")
    clock_states = ("wait_lse", "other_source", "unset", "sync", "invalid", "valid", "write_failed", "unknown")
    data.update(rtc_valid=flags & 1, hour12=(flags >> 1) & 1, waves_off=(flags >> 2) & 1,
                clock_left=(flags >> 3) & 1, wallpaper_ready=(flags >> 4) & 1,
                language=(flags >> 8) & 1, theme=(flags >> 16) & 3, overlay=(flags >> 24) & 3,
                prefs_status=pref_states[(flags >> 5) & 7], prefs_result=(flags >> 9) & 31,
                rtc_status=clock_states[(flags >> 26) & 7])
    if not data["intervals"]:
        return data
    if not data["sum_cycles"] or cpu_hz <= 0:
        raise ValueError("invalid XMB timing")
    mean = data["sum_cycles"] / data["intervals"]
    data.update(mean_ms=mean * 1000 / cpu_hz, fps=cpu_hz / mean,
                min_ms=data["min_cycles"] * 1000 / cpu_hz,
                max_ms=data["max_cycles"] * 1000 / cpu_hz)
    if data["navigation_intervals"]:
        if not data["navigation_sum_cycles"]:
            raise ValueError("invalid navigation timing")
        nav_mean = data["navigation_sum_cycles"] / data["navigation_intervals"]
        data.update(navigation_mean_ms=nav_mean * 1000 / cpu_hz,
                    navigation_fps=cpu_hz / nav_mean)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path)
    parser.add_argument("--cpu-hz", type=int, default=480_000_000)
    args = parser.parse_args()
    try:
        record = decode(args.dump.read_bytes(), args.cpu_hz)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    for name, value in record.items():
        if isinstance(value, float):
            value = f"{value:.3f}"
        elif name in {"magic", "integrity"}:
            value = f"0x{value:x}"
        print(f"{name}={value}")


if __name__ == "__main__":
    main()
