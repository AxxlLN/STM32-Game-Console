#!/usr/bin/env python3
"""Package the validated Stage 18.1 firmware as a reproducible XMB baseline."""
import argparse
import hashlib
from pathlib import Path
import zipfile

LIMITATIONS = b"""v0.4.0-xmb-shell (Stage 18.1 baseline)
CPU 480 MHz; SDMMC1 20 MHz, 4 bit; LCD SPI 40 MHz (experimental).
The 12.5 MHz LCD fallback is included.
Stage 20.3 passed the owner's physical checks. Stage 18.1 ADC conversions
were verified; PA0 voltage is unreliable and battery wiring diagnosis is deferred.
RTC backup power and audio (including MP3/WAV) are deferred.
This baseline precedes Stage 21 and does not execute games.
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--baseline", type=Path, default=Path("build/v0.4.0-xmb-shell-stage18.1"))
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    sdk = root / "build" / "stm32cubeh7"
    files = {"HARDWARE-LIMITATIONS.txt": LIMITATIONS}
    for line in (args.baseline / "SHA256SUMS").read_text().splitlines():
        checksum, name = line.split("  ", 1)
        data = (args.baseline / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != checksum:
            parser.error(f"baseline checksum mismatch for {name}")
        files[name] = data
    if len(files) != 13:
        parser.error("expected 12 Stage 18.1 firmware artifacts")
    for name, source in {
        "Console-MIT.txt": root / "LICENSE",
        "FreeRTOS-Kernel.txt": root / "third_party/FreeRTOS-Kernel/LICENSE.md",
        "STM32CubeH7.txt": sdk / "LICENSE.md",
        "STM32H7xx-HAL.txt": sdk / "Drivers/STM32H7xx_HAL_Driver/LICENSE.md",
        "CMSIS-Core.txt": sdk / "Drivers/CMSIS/LICENSE.txt",
        "CMSIS-STM32H7xx.txt": sdk / "Drivers/CMSIS/Device/ST/STM32H7xx/LICENSE.md",
        "FatFs.txt": sdk / "Middlewares/Third_Party/FatFs/LICENSE.md",
    }.items():
        files[f"licenses/{name}"] = source.read_bytes()
    for source in sorted((root / "licenses").glob("*.txt")):
        files[f"licenses/{source.name}"] = source.read_bytes()
    # Preserve the upstream copyright notices accompanying the exact FatFs sources.
    fatfs_dir = sdk / "Middlewares/Third_Party/FatFs/src"
    for name in ("ff.c", "option/unicode.c", "option/ccsbcs.c"):
        data = (fatfs_dir / name).read_bytes()
        files[f"licenses/FatFs-{Path(name).stem}-notice.txt"] = data[:data.index(b"*/")+2] + b"\n"
    files["SHA256SUMS"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, data in sorted(files.items())
    ).encode("ascii")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.output, "w", compression=zipfile.ZIP_STORED) as archive:
        for name, data in sorted(files.items()):
            item = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            item.create_system = 3
            item.external_attr = 0o100644 << 16
            archive.writestr(item, data)


if __name__ == "__main__":
    main()
