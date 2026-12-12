#!/usr/bin/env python3
"""Decode the integrated portableconsole v0.2 diagnostic record."""
import argparse
import struct
from pathlib import Path

MAGIC = 0x50433230
SIZE = 220
FIELDS = (
    "magic version size stage fault exception cpu_hz lcd_hz spi_profile device reset_flags caches "
    "uptime_ms polls missed max_poll_cycles buttons_seen buttons_released storage_result sector_count "
    "sd_hz sd_width mounted filesystem spi_blocks spi_errors dma2d_jobs dma2d_errors sd_errors idma_errors "
    "crc_errors sd_timeouts recoveries guards frame_integrity read_bps write_bps combined_bps "
    "pipeline_fps_milli frames intervals combined_ms combined_reads overlap_spi_reads overlap_dma2d_reads "
    "expected_crc actual_crc write_verified queue_dropped"
).split()


def decode(raw):
    if len(raw) != SIZE:
        raise ValueError(f"expected {SIZE} bytes, got {len(raw)}")
    result = dict(zip(FIELDS, struct.unpack_from("<49I", raw)))
    if (result["magic"], result["version"], result["size"]) != (MAGIC, 1, SIZE):
        raise ValueError("unexpected console diagnostic ABI")
    result["temporary"] = raw[196:212].split(b"\0", 1)[0].decode("ascii", "replace")
    result["bounce_guard"], result["overlap_checks"] = struct.unpack_from("<2I", raw, 212)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    try:
        stats = decode(args.dump.read_bytes())
    except (OSError, ValueError) as error:
        parser.error(str(error))
    for name, value in stats.items():
        show_hex = name in {"magic", "fault", "device", "reset_flags", "buttons_seen",
                            "buttons_released", "expected_crc", "actual_crc"}
        print(f"{name}={value:#010x}" if show_hex else f"{name}={value}")
    print(f"pipeline_fps={stats['pipeline_fps_milli'] / 1000:.3f}")
    if stats["combined_ms"]:
        print(f"wall_fps={1000 * stats['frames'] / stats['combined_ms']:.3f}")
        print(f"combined_MiB_s={stats['combined_bps'] / 1048576:.3f}")


if __name__ == "__main__":
    main()
