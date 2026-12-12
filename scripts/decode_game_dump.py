#!/usr/bin/env python3
"""Decode the Stage 21 GameRecord."""
import argparse
from pathlib import Path
import struct

FIELDS = ("magic version size state launches returns error storage_error entry bytes frames "
          "last_frame_us fps_milli input_drops arena_peak game_log close_errors").split()
RECORD = struct.Struct("<17I")
STATES = ("IDLE", "VALIDATING", "LOADING", "INITIALIZING", "RUNNING", "STOPPING", "CLEANUP")
ELF_ERRORS = ("OK", "IO", "HEADER", "ABI", "TABLE", "SEGMENT", "RANGE",
              "OVERLAP", "ENTRY", "MEMORY", "CANCEL")
CALLBACK_ERRORS = {0x100: "INIT", 0x101: "FRAME", 0x102: "STOP"}


def decode(data):
    if len(data) != RECORD.size:
        raise ValueError(f"expected {RECORD.size} bytes")
    record = dict(zip(FIELDS, RECORD.unpack(data)))
    if (record["magic"], record["version"], record["size"]) != (0x314D4147, 1, RECORD.size):
        raise ValueError("invalid game record header")
    return record


def render(record):
    for key, value in record.items():
        if key == "state" and value < len(STATES):
            value = STATES[value]
        if key == "error":
            value = ELF_ERRORS[value] if value < len(ELF_ERRORS) else CALLBACK_ERRORS.get(value, value)
        if key in ("magic", "entry", "game_log"):
            value = f"0x{value:08x}"
        yield f"{key}={value}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    try:
        for line in render(decode(args.dump.read_bytes())):
            print(line)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
