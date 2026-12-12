#!/usr/bin/env python3
"""Export Stage 13 RGB565 framebuffer patterns from the firmware C renderer."""

import argparse
import ctypes
import json
import os
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory
import zlib

WIDTH, HEIGHT = 320, 240
PATTERNS = (
    "red", "green", "blue", "white", "black", "color-bars", "horizontal-lines-1px",
    "vertical-lines-1px", "checkerboard-1x1", "checkerboard-8x8", "gradient",
    "deterministic-random", "moving-rectangle", "animation",
)


def png(path, pixels):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    stride = WIDTH * 3
    scanlines = b"".join(b"\0" + pixels[i:i + stride] for i in range(0, len(pixels), stride))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" +
                     chunk(b"IHDR", struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(scanlines)) + chunk(b"IEND", b""))


def frame(render, pattern, sequence):
    framebuffer = bytearray(WIDTH * HEIGHT * 2)
    pointer = (ctypes.c_uint8 * len(framebuffer)).from_buffer(framebuffer)
    for native_y in range(WIDTH):
        render(ctypes.byref(pointer, native_y * HEIGHT * 2), native_y, pattern, sequence)
    return framebuffer


def landscape(native):
    pixels = bytearray(WIDTH * HEIGHT * 3)
    for x in range(WIDTH):
        for y in range(HEIGHT):
            i = 2 * (x * HEIGHT + HEIGHT - 1 - y)
            value = native[i] << 8 | native[i + 1]
            red, green, blue = value >> 11, (value >> 5) & 63, value & 31
            j = 3 * (y * WIDTH + x)
            pixels[j:j + 3] = bytes(((red << 3) | (red >> 2),
                                     (green << 2) | (green >> 4),
                                     (blue << 3) | (blue >> 2)))
    return pixels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--animation", nargs="*", type=int, default=(100, 101, 127),
                        help="additional animation frame indices")
    args = parser.parse_args()
    if any(not 0 <= n <= 0xffffffff for n in args.animation):
        parser.error("frame indices must fit uint32")
    root = Path(__file__).resolve().parent.parent
    renderer = root / "bringup/display_highspeed/patterns.c"
    args.output.mkdir(parents=True, exist_ok=True)
    cases = [(p, 0) for p in range(len(PATTERNS))]
    cases.append((11, 1))
    cases.extend((12, i) for i in (7, 14))
    cases.extend((13, i) for i in args.animation if i)
    manifest = []
    with TemporaryDirectory() as directory:
        library = Path(directory) / "patterns.so"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
                        str(renderer), "-o", str(library)], check=True)
        firmware = ctypes.CDLL(str(library))
        render = firmware.high_render_row
        render.restype = None
        render.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_uint32]
        hash_frame = firmware.high_hash
        hash_frame.restype = ctypes.c_uint32
        hash_frame.argtypes = [ctypes.c_void_p, ctypes.c_uint]
        for p, n in dict.fromkeys(cases):
            native = frame(render, p, n)
            raw = (ctypes.c_uint8 * len(native)).from_buffer(native)
            suffix = f"-{n:03d}" if n or p in (12, 13) else ""
            name = f"{p:02d}-{PATTERNS[p]}{suffix}.png"
            png(args.output / name, landscape(native))
            manifest.append({"file": name, "pattern": p, "frame": n,
                             "framebuffer_fnv1a": f"0x{hash_frame(raw, len(native)):08x}"})

        # Reproduce the final LCD state when the regular benchmark has finished.
        native = frame(render, 13, 127)
        for native_y in range(WIDTH):
            offset = 2 * (native_y * HEIGHT + 104)
            native[offset:offset + 64] = bytes.fromhex("ff e0") * 32
        png(args.output / "final-animation-127-plus-partials.png", landscape(native))
    (args.output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    main()
