#!/usr/bin/env python3
"""Decode the v0.3 RTOS SWD record."""
import argparse
import struct
from pathlib import Path

MAGIC = 0x52544F53
SIZE = 360
FIELDS = (
    "magic version size scheduler uptime cpu_hz cpuid vtor prigroup basepri_limit "
    "tasks fpu_mask input_hz_milli polls missed poll_max_cycles input_drops "
    "input_queue_max input_queue_overflow storage_queue_max storage_queue_overflow "
    "pipeline_fps_milli frames spi_blocks dma2d_jobs read_bps combined_bps "
    "spi_errors dma2d_errors sd_errors idma_errors crc_errors sd_timeouts storage_status "
    "frame_guards storage_guards frame_integrity idle_entries "
    "assertion_line stack_overflows fault ipsr cfsr hfsr mmfar bfar shcsr msp psp"
).split()
NAMES = ("Input", "Graphics", "Storage", "System", "Idle")


def decode(raw):
    if len(raw) != SIZE:
        raise ValueError(f"expected {SIZE} bytes, got {len(raw)}")
    out = dict(zip(FIELDS, struct.unpack_from("<49I", raw)))
    if (out["magic"], out["version"], out["size"]) != (MAGIC, 1, SIZE):
        raise ValueError("unexpected RTOS record ABI")
    for key, offset in (("executions", 196), ("stack_words", 216), ("high_water", 236), ("priority", 256)):
        out[key] = dict(zip(NAMES, struct.unpack_from("<5I", raw, offset)))
    out["assert_file"] = raw[276:340].split(b"\0", 1)[0].decode("ascii", "replace")
    out["overflow_task"] = raw[340:356].split(b"\0", 1)[0].decode("ascii", "replace")
    out["msp_guard"], = struct.unpack_from("<I", raw, 356)
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    try:
        record = decode(args.dump.read_bytes())
    except (OSError, ValueError) as error:
        parser.error(str(error))
    hexadecimal = {"magic", "cpuid", "vtor", "basepri_limit", "fpu_mask", "fault",
                   "cfsr", "hfsr", "mmfar", "bfar", "shcsr", "msp", "psp"}
    for key, value in record.items():
        print(f"{key}={value:#010x}" if key in hexadecimal else f"{key}={value}")
    print(f"core=r{(record['cpuid'] >> 20) & 15}p{record['cpuid'] & 15}")
    print(f"input_hz={record['input_hz_milli'] / 1000:.3f}")
    print(f"pipeline_fps={record['pipeline_fps_milli'] / 1000:.3f}")


if __name__ == "__main__":
    main()
