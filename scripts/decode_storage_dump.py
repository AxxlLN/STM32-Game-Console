#!/usr/bin/env python3
"""Decode a little-endian bringup_storage_sdmmc v1 or v2 SWD dump."""
import argparse
import struct
from pathlib import Path

MAGIC = 0x53443136
SIZE = 0x448
SIZE_V2 = 0x478
HEADER = (
    "magic version size stage status error cpu_hz spi_hz kernel_hz init_hz sd_hz card_type "
    "block_size blocks bus_width card_state cid0 cid1 cid2 cid3 csd0 csd1 csd2 csd3 manufacturer "
    "filesystem clusters free_clusters cluster_bytes mount_attempts mount_failures reads writes "
    "crc_errors timeouts idma_errors recoveries integrity expected_crc actual_crc storage_guards "
    "frame_integrity fps_milli polling_missed graphics_errors dma2d_errors spi_errors polling_count "
    "polling_max_cycles full_frames read_bps write_bps combined_bps open_cycles seek_cycles benchmark_cpu_ppm "
    "temp_owned combined_reads combined_checked combined_cpu_ppm fs_mount_errors"
).split()
FIRST = "error status hal_error clkcr dctrl dcount idmactrl idmabase0 resp1 sector count cycle".split()
TOTALS = "capacity fs_capacity fs_free read_bytes written_bytes cache_cycles wait_cycles cpu_cycles".split()
RATE = "size samples errors min_cycles mean_cycles max_cycles p95_cycles p99_cycles bytes_per_sec single_reads multi_reads".split()
TAIL = (
    "seek_count seek_min seek_mean seek_max sd_errors scan_status polling_hz_milli combined_elapsed_ms "
    "spi_blocks dma2d_jobs overlap_spi_reads overlap_dma2d_reads"
).split()
V2_FIELDS = (
    "operation_result error_stage error_op error_offset error_file_size error_lane "
    "read_state temp_state scan_timeouts fps_intervals read_completed_lanes free_valid"
).split()
OPS = ("UI", "OPEN", "READ_SEEK", "READ", "COMBINED_SEEK", "COMBINED_READ", "WRITE", "SCAN", "MOUNT", "DELETE", "SYSTEM")
ERRORS = (
    "OK INVALID PATH NAME_LONG NOT_MOUNTED NO_RESPONSE CARD FILESYSTEM NOT_FOUND EXISTS ACCESS BUSY "
    "NO_SPACE IO TIMEOUT CRC IDMA EOF RANGE INTEGRITY FILE_TOO_SMALL"
).split()


def decode(data):
    if len(data) not in (SIZE, SIZE_V2):
        raise ValueError(f"unexpected Stage 16 size {len(data)} bytes")
    header = dict(zip(HEADER, struct.unpack_from("<61I", data)))
    version = 1 if len(data) == SIZE else 2
    if (header["magic"], header["version"], header["size"]) != (MAGIC, version, len(data)):
        raise ValueError("wrong Stage 16 magic, version or size")
    header.update(zip(TOTALS, struct.unpack_from("<8Q", data, 296)))
    header.update(zip(TAIL, struct.unpack_from("<12I", data, 1044)))
    header["temporary"] = data[1020:1036].split(b"\0")[0].decode("ascii", "replace")
    header["product"] = data[1036:1044].split(b"\0")[0].decode("ascii", "replace")
    first = dict(zip(FIRST, struct.unpack_from("<12I", data, 244)))
    rates = [dict(zip(RATE, struct.unpack_from("<11I", data, 360 + i * 44))) for i in range(15)]
    if version == 2:
        header.update(zip(V2_FIELDS, struct.unpack_from("<12I", data, SIZE)))
    else:
        header["free_valid"] = int(header["scan_status"] == 1)
    return header, first, rates


def decode_name(value, names):
    return names[value] if value < len(names) else hex(value)


def report(data):
    header, first, rates = decode(data)
    version = header["version"]
    error = decode_name(header["error"], ERRORS)
    print(f"Stage 16 v{version}, last_error={error}")
    if version == 2:
        print(f"operation_result={decode_name(header['operation_result'], ERRORS)} "
              f"last_error_op={decode_name(header['error_op'], OPS)}")
    for key, value in header.items():
        if key in {"magic", "manufacturer", "expected_crc", "actual_crc"} or key.startswith(("cid", "csd")):
            print(f"{key}={value:#010x}")
        elif key in ("free_clusters", "fs_free") and not header["free_valid"]:
            print(f"{key}=unknown (raw={value})")
        else:
            print(f"{key}={value}")
    hz = header["cpu_hz"]
    if hz:
        print(f"max_poll_us={header['polling_max_cycles'] * 1e6 / hz:.3f}")
        print(f"open_ms={header['open_cycles'] * 1000 / hz:.3f} seek_mean_ms={header['seek_mean'] * 1000 / hz:.3f}")
        print(f"cache_ms={header['cache_cycles'] * 1000 / hz:.3f}")
    print(f"polling_hz={header['polling_hz_milli'] / 1000:.3f}")
    for key in ("read_bps", "write_bps", "combined_bps"):
        speed = header[key]
        print(f"{key}: {speed / 1e6:.3f} MB/s, {speed / (1024 * 1024):.3f} MiB/s")
    if header["combined_elapsed_ms"]:
        print(f"combined_frames_per_wall_second={header['full_frames'] * 1000 / header['combined_elapsed_ms']:.3f}")
    print(f"combined_fps={header['fps_milli'] / 1000:.3f}")
    print(f"benchmark_driver_cpu_percent={header['benchmark_cpu_ppm'] / 10000:.3f}")
    print(f"combined_driver_cpu_percent={header['combined_cpu_ppm'] / 10000:.3f}")
    if first["error"]:
        print("first error " + " ".join(f"{key}={value:#010x}" for key, value in first.items()))
    for i, row in enumerate(rates):
        if not row["samples"] and not row["errors"]:
            continue
        mode = "sequential" if i < 7 else "random" if i < 14 else "write blocks"
        speed = row["bytes_per_sec"]
        print(f"{mode} {row['size']} B  {speed / 1e6:.3f} MB/s  {speed / (1024 * 1024):.3f} MiB/s")
        print(f"  samples={row['samples']} errors={row['errors']} "
              f"single={row['single_reads']} multi={row['multi_reads']}")
        if hz:
            print("  " + " ".join(f"{key}={row[key + '_cycles'] * 1000 / hz:.3f} ms"
                                  for key in ("min", "mean", "max", "p95", "p99")))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    try:
        report(args.dump.read_bytes())
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
