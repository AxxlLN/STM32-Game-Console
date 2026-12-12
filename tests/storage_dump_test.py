import struct
import unittest

from decode_storage_dump import MAGIC, SIZE, SIZE_V2, decode


class StorageDumpTest(unittest.TestCase):
    def test_v2_history_and_valid_zero(self):
        raw = bytearray(SIZE_V2)
        struct.pack_into("<7I", raw, 0, MAGIC, 2, SIZE_V2, 0, 2, 20, 480000000)
        struct.pack_into("<12I", raw, SIZE, 0, 4, 1, 0, 120, 0, 4, 3, 0, 12, 7, 1)
        header, _, _ = decode(raw)
        self.assertEqual((header["operation_result"], header["error"], header["error_stage"]), (0, 20, 4))
        self.assertEqual((header["free_valid"], header["fs_free"]), (1, 0))
        self.assertEqual(header["error_file_size"], 120)

    def test_layout(self):
        raw = bytearray(SIZE)
        struct.pack_into("<7I", raw, 0, MAGIC, 1, SIZE, 7, 2, 0, 480000000)
        struct.pack_into("<II", raw, 244, 15, 2)
        struct.pack_into("<Q", raw, 296, 64 * 1024**3)
        struct.pack_into("<11I", raw, 360, 512, 24, 0, 20, 42, 110, 92, 110, 12345, 24, 0)
        raw[1020:1034] = b"/SD161234.TMP\0"
        raw[1036:1042] = b"MICRO\0"
        struct.pack_into("<6I", raw, 1044, 10, 400, 555, 900, 3, 1)
        header, first, rates = decode(raw)
        self.assertEqual((header["stage"], header["cpu_hz"], header["capacity"]), (7, 480000000, 64 << 30))
        self.assertEqual((header["temporary"], header["product"]), ("/SD161234.TMP", "MICRO"))
        self.assertEqual((header["seek_mean"], header["sd_errors"]), (555, 3))
        self.assertEqual((first["error"], first["status"]), (15, 2))
        self.assertEqual((rates[0]["p95_cycles"], rates[0]["single_reads"]), (92, 24))
        with self.assertRaises(ValueError):
            decode(raw[:-1])
        struct.pack_into("<I", raw, 1064, 0)
        header, _, _ = decode(raw)
        self.assertEqual(header["free_valid"], 0)
        struct.pack_into("<I", raw, 4, 2)
        with self.assertRaises(ValueError):
            decode(raw)


if __name__ == "__main__":
    unittest.main()
