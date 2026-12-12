import struct
import unittest

from decode_console_dump import MAGIC, SIZE, decode


class ConsoleDumpTest(unittest.TestCase):
    def test_layout_and_validation(self):
        dump = bytearray(SIZE)
        struct.pack_into("<7I", dump, 0, MAGIC, 1, SIZE, 9, 0, 0, 480000000)
        struct.pack_into("<I", dump, 38 * 4, 30584)
        dump[196:210] = b"/SD16D815.TMP\0"
        struct.pack_into("<2I", dump, 212, 1, 2)
        value = decode(dump)
        self.assertEqual((value["stage"], value["cpu_hz"], value["pipeline_fps_milli"]), (9, 480000000, 30584))
        self.assertEqual((value["temporary"], value["bounce_guard"], value["overlap_checks"]), ("/SD16D815.TMP", 1, 2))
        with self.assertRaises(ValueError):
            decode(dump[:-4])
        dump[4] = 2
        with self.assertRaises(ValueError):
            decode(dump)


if __name__ == "__main__":
    unittest.main()
