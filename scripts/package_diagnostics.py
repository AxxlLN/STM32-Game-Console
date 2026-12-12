#!/usr/bin/env python3
"""Bundle built diagnostic images and binary redistribution notices."""
import argparse
import hashlib
import io
import json
import zipfile
from pathlib import Path


def add(archive, name, data):
    item = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
    item.create_system = 3
    item.external_attr = 0o100644 << 16
    archive.writestr(item, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)


def pack(source, diagnostics, fallback, sdk, output):
    presets = json.loads((source / "CMakePresets.json").read_text())["buildPresets"]
    images = {}
    for preset in presets:
        name = preset["name"]
        if not name[:2].isdigit():
            continue
        image, = preset["targets"]
        for ext in ("bin", "hex"):
            filename = f"{image}.{ext}"
            images[f"stages/{name}/{filename}"] = diagnostics / preset["configurePreset"] / filename
    for ext in ("bin", "hex"):
        filename = f"portableconsole.{ext}"
        images[f"fallback-12.5mhz/{filename}"] = fallback / filename

    licenses = {
        "licenses/Console-MIT.txt": (source / "LICENSE").read_bytes(),
        "licenses/CMSIS-Core.txt": (sdk / "Drivers/CMSIS/LICENSE.txt").read_bytes(),
        "licenses/CMSIS-STM32H7xx.txt": (sdk / "Drivers/CMSIS/Device/ST/STM32H7xx/LICENSE.md").read_bytes(),
        "licenses/STM32H7xx-HAL.txt": (sdk / "Drivers/STM32H7xx_HAL_Driver/LICENSE.md").read_bytes(),
    }
    for name in ("Newlib-COPYING.txt", "GCC-COPYING.RUNTIME.txt", "GCC-COPYING3.txt"):
        licenses[f"licenses/{name}"] = (source / "licenses" / name).read_bytes()
    freertos = source / "third_party/FreeRTOS-Kernel/LICENSE.md"
    if freertos.is_file():
        licenses["licenses/FreeRTOS-Kernel.txt"] = freertos.read_bytes()
    fatfs = (sdk / "Middlewares/Third_Party/FatFs/src/ff.c").read_bytes()
    licenses["licenses/FatFs.txt"] = fatfs[:fatfs.index(b"*/") + 2] + b"\n"
    cp437 = (sdk / "Middlewares/Third_Party/FatFs/src/option/ccsbcs.c").read_bytes()
    licenses["licenses/FatFs-CCSBCS.txt"] = cp437[:cp437.index(b"*/") + 2] + b"\n"
    manifest = []
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w") as archive:
        for name, path in sorted(images.items()):
            payload = path.read_bytes()
            manifest.append(f"{hashlib.sha256(payload).hexdigest()}  {name}\n")
            add(archive, name, payload)
        for name, payload in sorted(licenses.items()):
            add(archive, name, payload)
        add(archive, "SHA256SUMS", "".join(manifest).encode("ascii"))
    output.write_bytes(data.getvalue())
    print(f"{len(images)} firmware files in {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("source", "diagnostics", "fallback", "sdk", "output"):
        parser.add_argument(f"--{option}", required=True, type=Path)
    args = parser.parse_args()
    try:
        pack(**vars(args))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
