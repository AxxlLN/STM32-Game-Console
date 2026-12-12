#!/usr/bin/env python3
"""Decode v1 and v2 battery SWD records."""
import argparse
from pathlib import Path
import struct

FIELDS = (
    "magic version size adc_raw vref_raw vdda_mv input_mv raw_mv filtered_mv percent "
    "divider_ppm sample_count adc_errors adc_timeouts status adc_status rgb_status "
    "vref_cal batches adc_phase failed_phase notice notice_id rgb_override"
).split()
REG_COMMON = (
    "device gpioa_moder gpioa_pupdr gpioa_afr0 syscfg_pmcr rcc_cr pllckselr pllcfgr "
    "pll2divr pll2fracr d3ccipr ahb1enr ahb4enr adc12_ccr adc3_ccr"
).split()
REG_ADC = "pcsel sqr1 smpr1 smpr2 difsel cfgr cfgr2 cr isr last_isr calfact calfact2".split()
REG_FIELDS = REG_COMMON + [f"{adc}_{reg}" for adc in ("adc1", "adc3") for reg in REG_ADC]
FIELDS_V2 = FIELDS + (
    "invalid_reason vref_rejects voltage_rejects last_success adc_hz "
    "adc1_min adc1_max adc1_count adc3_min adc3_max adc3_count"
).split() + REG_FIELDS
RECORD = struct.Struct("<" + "I" * len(FIELDS))
RECORD_V2 = struct.Struct("<" + "I" * len(FIELDS_V2))
HEADER = struct.Struct("<III")
MAGIC = 0x31544142
ADC = ("WAIT", "OK", "OVERRUN", "TIMEOUT", "INVALID", "CLOCK", "CONFIG")
PHASES = ("POWER", "REGULATOR", "CAL_PA0", "CAL_REF", "ENABLE", "PERIOD",
          "PA0", "REF", "RETRY", "CAL_SETTLE")
REASONS = ("NONE", "PA0_CODE", "VREF_CODE", "VREF_CAL", "VDDA_RANGE", "DIVIDER",
           "VBAT_LOW", "VBAT_HIGH")


def decode(data):
    if len(data) < HEADER.size:
        raise ValueError("truncated battery record")
    magic, version, size = HEADER.unpack_from(data)
    if magic != MAGIC or version not in (1, 2):
        raise ValueError("invalid battery record header")
    fields, record = (FIELDS, RECORD) if version == 1 else (FIELDS_V2, RECORD_V2)
    if size != record.size or len(data) != size:
        raise ValueError(f"expected {record.size} bytes, header says {size}, got {len(data)}")
    return dict(zip(fields, record.unpack(data)))


def named(value, names):
    return names[value] if value < len(names) else f"UNKNOWN({value})"


def render(record):
    version = record["version"]
    yield f"Battery v{version}  size={record['size']}"
    fields = FIELDS if version == 1 else FIELDS_V2
    for field in fields[3:]:
        value = record[field]
        if field in REG_FIELDS:
            value = f"0x{value:08x}"
        elif field == "status":
            value = named(value, ("UNKNOWN", "ESTIMATE"))
        elif field == "adc_status":
            value = named(value, ADC)
        elif field in ("adc_phase", "failed_phase", "last_success"):
            missing = value == 0xFFFFFFFF or (field == "failed_phase" and not record["adc_errors"])
            value = "--" if missing else named(value, PHASES)
        elif field == "invalid_reason":
            value = named(value, REASONS)
        elif field == "rgb_status":
            value = named(value, ("OFF", "RED", "GREEN", "YELLOW", "BLUE", "MAGENTA", "CYAN", "WHITE"))
        elif field == "notice":
            value = named(value, ("NONE", "LOW", "CRITICAL"))
        elif field == "percent" and record["status"] != 1:
            value = "--"
        yield f"{field}={value}"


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
