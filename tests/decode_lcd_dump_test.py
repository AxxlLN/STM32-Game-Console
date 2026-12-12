import struct
import unittest

from decode_lcd_dump import decode


class DecoderTest(unittest.TestCase):
    def test_07_uses_legacy_trailer_layout(self):
        raw = bytearray(1616)
        struct.pack_into("<8I", raw, 0, 0x4C494431, 1, 7, 2, 132, 132, 0xFFFFFFFF, 12)
        raw[32:44] = bytes.fromhex("00 30 80 00 FF FF FF 00 02 03 01 00")
        image, header, records = decode(raw)
        self.assertEqual((image, header["completed_samples"]), ("07", 132))
        first = records[0]
        self.assertEqual((first["sdo"], first["sda"]), (b"\x00\x30\x80", b"\xff" * 3))
        self.assertEqual((first["dummy_sdo"], first["dummy_sda"]), (0, 1))
        self.assertEqual((first["idle"], first["trailing"]), (3, 1))
        self.assertEqual((records[22]["pull"], records[44]["phase"]), ("down", "sleep-out"))
        self.assertEqual(records[-1]["command"], 0xDC)

    def test_09_identifies_families_and_ignores_unpublished_records(self):
        raw = bytearray(2532)
        struct.pack_into("<8I", raw, 0, 0x4C435339, 1, 2, 0, 0, 2, 105, 204)
        offset = 84 + 104 * 12
        raw[offset:offset + 12] = bytes.fromhex("00 93 41 00 FF FF FF 00 A5 FF FF 02")
        image, _, records = decode(raw)
        self.assertEqual((image, len(records)), ("09", 105))
        self.assertEqual(records[95]["family"], "ST7789V")
        self.assertEqual(records[96]["family"], "ILI9341")
        self.assertEqual(records[96]["phase"], "reset")
        last = records[-1]
        self.assertEqual((last["command"], last["sdo"]), (0xD3, bytes.fromhex("00 93 41")))
        self.assertEqual((last["dummy_bits"], last["dummy_sdo"], last["trailing"]), (8, 0xA5, None))

    def test_rejects_bad_layout_and_counters(self):
        raw = bytearray(2532)
        struct.pack_into("<8I", raw, 0, 0x4C435339, 1, 3, 0, 0, 0, 205, 204)
        with self.assertRaisesRegex(ValueError, "counters"):
            decode(raw)
        with self.assertRaisesRegex(ValueError, "expects"):
            decode(raw[:-1])
        raw[0] = 0
        with self.assertRaisesRegex(ValueError, "magic"):
            decode(raw)

    def test_10_reads_registers_and_calculates_throughput(self):
        raw = bytearray(912)
        struct.pack_into("<20I", raw, 0, 0x4C535031, 1, 3, 8000000, 8000000,
                         64000000, 8, 0, 64000000, 0, 50, 153600, 2, 1, 0, 5, 0, 17, 4, 0)
        struct.pack_into("<4I", raw, 528, 1000000, 64000000, 64, 1000000)
        struct.pack_into("<4IQ", raw, 544, 2, 64000000, 32000000, 64000000, 96000000)
        struct.pack_into("<4IQ", raw, 568, 1, 640000, 640000, 640000, 640000)
        raw[144 + 16 * 12:144 + 16 * 12 + 3] = b"\x81\x81\xb3"
        image, header, records = decode(raw)
        self.assertEqual((image, len(records)), ("10", 17))
        self.assertEqual((records[-1]["phase"], records[-1]["sdo"]), ("configured", b"\x81\x81\xb3"))
        full = header["rates"][0]["full"]
        self.assertEqual((full["mean_ms"], full["min_ms"], full["max_ms"]), (750, 500, 1000))
        self.assertEqual(full["payload_Bps"], 204800)
        self.assertAlmostEqual(full["updates_per_s"], 4 / 3)
        self.assertEqual(header["rates"][0]["rect"]["payload_Bps"], 256000)
        self.assertEqual(header["rates"][1]["full"], {"count": 0})

    def test_11_dma_efficiency_and_separate_render_time(self):
        raw = bytearray(1024)
        struct.pack_into("<24I", raw, 0, 0x4C444D31, 1, 7, 64000000,
                         12500000, 100000000, 8, 1, 0, 2, 1, 7, 0, 7,
                         0, 128, 0, 0, 0, 0, 309760, 0, 0, 0)
        struct.pack_into("<20I", raw, 96, *([0] * 11), 38, *([0] * 8))
        struct.pack_into("<8I7Q", raw, 176 + 6 * 88, 12500000, 0, 2, 2, 1, 307200, 7, 0,
                         12800000, 1280000, 16000000, 640000, 320000, 640, 128000)
        image, header, records = decode(raw)
        self.assertEqual((image, records, header["snapshot"]["mux_ccr"]), ("11", [], 38))
        result = header["dma_rates"][6]
        self.assertEqual(result["transport"]["mean_ms"], 100)
        self.assertEqual(result["transport"]["payload_Bps"], 1536000)
        self.assertAlmostEqual(result["transport"]["spi_efficiency_pct"], 98.304)
        self.assertEqual(result["transport"]["updates_per_s"], 10)
        self.assertEqual(result["pipeline"]["mean_ms"], 125)
        self.assertEqual(result["generation_ms_per_frame_equivalent"], 10)
        self.assertEqual(result["rect"]["mean_ms"], 2)
        self.assertEqual(result["irq_ms_total"], 0.01)
        with self.assertRaisesRegex(ValueError, "1024"):
            decode(raw[:-1])

    def test_11_v2_reports_earliest_gpio_failure_and_keeps_v1_readable(self):
        raw = bytearray(1024)
        struct.pack_into("<9I", raw, 0, 0x4C444D31, 2, 0, 64000000, 0, 0, 0, 0, 0x5A)
        struct.pack_into("<16I", raw, 0x370, 2, 3, *([0] * 12), 0x10, 0x10)
        struct.pack_into("<7I", raw, 0x3B0, 2, 0, 0x5A, 0x58020410, 0x8000, 0x8000, 0x10)
        struct.pack_into("<7I", raw, 0x3CC, 10, 1, 0x55, 0x40013014, 0x1008, 0x1008, 0)
        _, header, _ = decode(raw)
        self.assertEqual(header["error_name"], "DMA_CS_LOW")
        self.assertEqual(header["early"]["stage_name"], "GPIO initialization")
        self.assertEqual(header["early"]["first"]["actual"], 0x10)
        self.assertEqual(header["early"]["last"]["error_name"], "DMA_TIMEOUT")
        struct.pack_into("<I", raw, 4, 1)
        _, original, _ = decode(raw)
        self.assertEqual(original["error_name"], "DMA_CS_LOW")
        self.assertNotIn("early", original)

    def test_11_fifo_failure_and_register_flags(self):
        raw = bytearray(1024)
        struct.pack_into("<9I", raw, 0, 0x4C444D31, 3, 1, 64000000, 1000000, 64000000, 64, 0, 0x5B)
        struct.pack_into("<13I", raw, 96, 0xEFFF0000, 0x1201, 0xF000, 0x50078007,
                         0x84420000, 1, 0x20457, 0xEFEE, 0x40013020, 0x24000480, 0x87, 38, 0)
        struct.pack_into("<6I", raw, 0x3E8, 0x20030450, 1, 2, 1, 0xEFEE, 3)
        image, header, _ = decode(raw)
        self.assertEqual((image, header["error_name"]), ("11", "DMA_FIFO_ERROR"))
        self.assertEqual(header["early"]["dbgmcu_idcode"], 0x20030450)
        self.assertEqual(header["early"]["first_irq_ndtr"], 61422)
        fields = header["decoded_registers"]
        self.assertEqual(fields["DMA_LISR"]["flags"], ["FEIF0"])
        self.assertEqual(fields["DMA_S0CR"]["flags"], ["EN", "DMEIE", "TEIE", "TCIE", "MINC"])
        self.assertEqual(fields["DMA_S0FCR"]["mode"], "FIFO")
        self.assertEqual(fields["SPI_SR"], {"flags": [], "RXPLVL": 0, "CTSIZE": 61439})
        self.assertEqual(fields["SPI_CR2"]["TSIZE"], 61440)
        self.assertEqual(fields["SPI_CFG1"]["MBR_div"], 64)
        self.assertEqual(fields["SPI_CFG2"]["COMM"], 1)


    def test_11_v4_decodes_frozen_launch_and_first_fault_independently(self):
        raw = bytearray(2048)
        struct.pack_into("<9I", raw, 0, 0x4C444D31, 4, 3, 64000000, 8000000,
                         64000000, 8, 0, 0x5B)
        struct.pack_into("<I", raw, 96 + 5 * 4, 1)
        struct.pack_into("<24I", raw, 0x400, 2, 8000000, 1, 16, 0x24000800, 0x24026000,
                         0, 0, 0x1234, 0, 0x1234, 0, 1, 61440, 0, 61440,
                         123, 133, 145, 160, 0xAF, 61440, 0, 2)
        struct.pack_into("<20I", raw, 0x460, 0, 0x1000, 0, 0x20070007, 0x84420000,
                         0, 0x824456, 61440, 0x40013020, 0x2400F800, 0xA7, 38, 0,
                         0, 0, 0, 0, 0, 1, 0)
        struct.pack_into("<12I", raw, 0x4B0, 0, 0x40, 0x440, 1, 0, 0x40, 0x440, 1,
                         0x1008, 0x20, 0, 61440)
        _, header, _ = decode(raw)
        trace = header["v4"]
        self.assertEqual(trace["profile_name"], "word-incr4")
        self.assertEqual((trace["before_count"], trace["before_offset"]), (61440, 61440))
        self.assertEqual(trace["before_decoded"]["DMA_LISR"]["flags"], [])
        self.assertEqual(header["decoded_registers"]["DMA_LISR"]["flags"], ["FEIF0"])
        self.assertEqual(trace["before_launch"]["mux_ccr"], 38)
        self.assertEqual(trace["completed_spi_sr"], 0x1008)
        self.assertEqual(trace["completed_ndtr"], 0)
        self.assertEqual(trace["cstart_to_error_irq_cycles"], 15)
        self.assertAlmostEqual(trace["cstart_to_error_irq_ns"], 234.375)
        struct.pack_into("<I", raw, 0x400, 8)
        struct.pack_into("<I", raw, 0x458, 61424)
        new_trace = decode(raw)[1]["v4"]
        self.assertEqual(new_trace["profile_name"], "highspeed-optimized")
        self.assertEqual(new_trace["spi_prime_bytes"], 16)
        with self.assertRaisesRegex(ValueError, "2048"):
            decode(raw[:1024])


    def test_12_performance_clock_and_embedded_dma(self):
        raw = bytearray(4096)
        struct.pack_into("<12I", raw, 0, 0x50434C32, 1, 4096, 15, 2, 0, 0x20036450,
                         0, 480000000, 480000000, 480000000, 240000000)
        struct.pack_into("<3I", raw, 120, 4800000, 8, 8 * 153600)
        struct.pack_into("<7I", raw, 384, 0x24051000, 8192, 1, 1920, 1920, 960, 960)
        struct.pack_into("<9I", raw, 2048, 0x4C444D31, 4, 7, 480000000, 12500000,
                         100000000, 8, 1, 0)
        image, header, records = decode(raw)
        self.assertEqual((image, records), ("12", []))
        self.assertEqual((header["dev_id"], header["rev_id"]), (0x450, 0x2003))
        self.assertEqual(header["raw_render_ms_per_frame"], 1.25)
        self.assertEqual(header["memory"][0]["copy_us"], 2)
        self.assertEqual(header["embedded_dma"]["kernel_hz"], 100000000)
        raw[2048:2056] = bytes(8)
        self.assertNotIn("embedded_dma", decode(raw)[1])
        with self.assertRaisesRegex(ValueError, "4096"):
            decode(raw[:-1])


    def test_13_pipeline_percentiles_and_nested_failure_data(self):
        raw = bytearray(8192)
        struct.pack_into("<16I", raw, 0, 0x48535031, 1, 8192, 9, 2, 0, 0x20036450,
                         0, 480000000, 240000000, 40000000, 40000000, 160000000, 4, 2, 3)
        offset = 264 + 584 * 2
        cycles = [14800000] * 95 + [14900000] * 4 + [16000000]
        struct.pack_into("<7Q4I", raw, offset, sum(cycles), 1, 2, 3, 4, 5, 6, 100, 153600, 300, 0)
        struct.pack_into("<100I", raw, offset + 72, *reversed(cycles))
        struct.pack_into("<3I", raw, 4096, 0x50434C32, 1, 4096)
        struct.pack_into("<2I", raw, 6144, 0x4C444D31, 4)
        struct.pack_into("<I", raw, 184 + 20, 1)
        image, header, records = decode(raw)
        self.assertEqual((image, records), ("13", []))
        self.assertEqual(header["last_failure_registers"]["dma_lisr"], 1)
        metric = header["high_metrics"]["pipeline"]
        self.assertAlmostEqual(metric["p95_ms"], 148 / 4.8)
        self.assertAlmostEqual(metric["p99_ms"], 149 / 4.8)
        self.assertAlmostEqual(metric["max_ms"], 100 / 3)
        self.assertGreater(metric["updates_per_s"], 30)
        self.assertEqual(header["embedded_performance"]["embedded_dma"]["version"], 4)
        struct.pack_into("<4I", raw, 2600, 17, 17, 127, 6000)
        _, static, _ = decode(raw)
        self.assertEqual(static["status_name"], "static sweep complete")
        self.assertEqual((static["static_case"], static["static_frame"]), (17, 127))
        with self.assertRaisesRegex(ValueError, "8192"):
            decode(raw[:-1])


    def test_13_stress_extension_and_64bit_counters(self):
        raw = bytearray(8192)
        struct.pack_into("<16I", raw, 0, 0x48535031, 1, 8192, 9, 2, 0, 0x20036450,
                         0, 480000000, 240000000, 40000000, 40000000, 160000000, 4, 2, 3)
        struct.pack_into("<3I", raw, 33 * 4, 1, 58000, 483)
        struct.pack_into("<Q", raw, 176, 864000000000)
        self.assertNotIn("stress_detail", decode(raw)[1])
        payload = 58000 * 153600 + 483 * 2560
        struct.pack_into("<4I3Q16I", raw, 2616, 1, 1800, 201, 15000000,
                         payload, 58000 * 14880000, 483 * 264000,
                         14880000, 14880000, 264000, 264000, 58000, 483,
                         174483, 174483, 0, 0, 0, 0, 0, 484, 484, 0)
        header = decode(raw)[1]
        self.assertEqual(header["stress_seconds"], 1800)
        self.assertAlmostEqual(header["stress_full_fps"], 58000 / 1800)
        self.assertEqual(header["stress_detail"]["bytes"], payload)
        self.assertEqual(header["stress_detail"]["wraps"], 201)
        self.assertAlmostEqual(header["stress_detail"]["full_mean_ms"], 31)


    def test_14_metrics_and_dma2d_snapshot(self):
        raw = bytearray(4096)
        struct.pack_into("<9I", raw, 0, 0x47584634, 1, 4096, 7, 2, 0,
                         0x20030450, 480000000, 40000000)
        struct.pack_into("<7I", raw, 128, 1, 0x20, 0x24040000, 0, 0x24000000, 0x102, 0x200002)
        struct.pack_into("<6I", raw, 156 + 17 * 112, 153600, 307200, 2, 0, 14400000, 15360000)
        struct.pack_into("<2I", raw, 3180, 3, 10)
        image, values, _ = decode(raw)
        self.assertEqual((image, values["format_checks"], values["frame_integrity"]), ("14", 10, 3))
        self.assertEqual(values["dma2d_fault"]["isr"], 0x20)
        self.assertEqual(values["graphics_metrics"]["full_pipeline"]["mean_ms"], 31)
        self.assertEqual(values["graphics_metrics"]["full_pipeline"]["p95_ms"], 32)
        self.assertNotIn("mean_ms", values["graphics_metrics"]["cpu_copy"])
        with self.assertRaisesRegex(ValueError, "4096"):
            decode(raw[:-1])


    def test_15_layout(self):
        raw = bytearray(1024)
        struct.pack_into("<11I", raw, 0, 0x494E5035, 1, 1024, 5, 1, 0,
                         480000000, 40000000, 0x201, 0x201, 0x3FF)
        struct.pack_into("<I", raw, 192 + 9 * 4, 42)
        struct.pack_into("<I", raw, 472 + 10 * 4, 0x20)
        struct.pack_into("<I", raw, 520, 3)
        image, values, records = decode(raw)
        self.assertEqual((image, values["tested_buttons_mask"], records), ("15", 0x3FF, []))
        self.assertEqual(values["press_count"][9], 42)
        self.assertEqual(values["first_error_snapshot"]["dma2d_isr"], 0x20)
        self.assertEqual(values["frame_integrity"], 3)
        with self.assertRaisesRegex(ValueError, "1024"):
            decode(raw[:-1])
        struct.pack_into("<I", raw, 8, 0)
        with self.assertRaisesRegex(ValueError, "invalid Stage 15 size"):
            decode(raw)


if __name__ == "__main__":
    unittest.main()
