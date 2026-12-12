from decode_battery_dump import MAGIC, FIELDS_V2, RECORD, RECORD_V2, decode, render

data = RECORD.pack(MAGIC, 1, 96, *range(21))
record = decode(data)
assert RECORD.size == 96
assert record["adc_raw"] == 0 and record["vref_raw"] == 1
assert record["status"] == 11 and record["rgb_override"] == 20
fixture = dict.fromkeys(FIELDS_V2, 0)
fixture.update(magic=MAGIC, version=2, size=296, adc_raw=167, vref_raw=25516,
               adc_status=1, invalid_reason=6, voltage_rejects=38,
               adc_hz=4_000_000, last_success=7, failed_phase=0xFFFFFFFF,
               adc1_pcsel=1 << 16, adc1_sqr1=16 << 6)
v2 = RECORD_V2.pack(*(fixture[name] for name in FIELDS_V2))
assert RECORD_V2.size == 296
assert decode(v2) == fixture
lines = list(render(decode(v2)))
assert "adc_status=OK" in lines and "invalid_reason=VBAT_LOW" in lines
assert "last_success=REF" in lines and "failed_phase=--" in lines
assert "adc1_pcsel=0x00010000" in lines
assert "adc1_sqr1=0x00000400" in lines
for invalid in (data[:-1], bytes(96), data + b"\x00", v2[:-1], v2+b"\x00"):
    try:
        decode(invalid)
    except ValueError:
        pass
    else:
        raise AssertionError("accepted invalid dump")
