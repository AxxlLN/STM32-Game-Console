#!/usr/bin/env python3
"""Stage the original SDK demo without writing to an SD card."""
import json
from pathlib import Path
import shutil
import struct
import sys


def icon() -> bytes:
    width = height = 24
    pixels = bytearray()
    for y in range(height):
        for x in range(width):
            distance = abs(x-11) + abs(y-11)
            color = (234, 250, 255) if distance < 5 else (22, 198, 230) if distance < 10 else (8, 28, 52)
            pixels.extend(reversed(color))
    return (struct.pack("<2sIHHI", b"BM", 54+len(pixels), 0, 0, 54)
            + struct.pack("<IiiHHIIiiII", 40, width, height, 1, 24, 0, len(pixels), 0, 0, 0, 0)
            + pixels)


def main():
    src, out = map(Path, sys.argv[1:])
    out.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, out / "game.elf")
    manifest = {"name": "RAM Runner", "version": "1.0", "executable": "game.elf", "icon": "icon.bmp",
                "sdk": 1, "arena_bytes": 4,
                "description": "Collect the gold markers. Hold L or R to change speed. A saves and verifies the score. B returns to XMB."}
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    (out / "icon.bmp").write_bytes(icon())
    (out / "resource.txt").write_bytes(b"SD RESOURCE LOADED")


if __name__ == "__main__":
    main()
