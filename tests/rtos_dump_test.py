import struct
import unittest

from decode_rtos_dump import MAGIC, SIZE, decode, FIELDS


class RtosDumpTest(unittest.TestCase):
    def test_layout(self):
        self.assertEqual(len(FIELDS), 49)
        raw = bytearray(SIZE)
        struct.pack_into("<10I", raw, 0, MAGIC, 1, SIZE, 2, 1234, 480000000, 0x411FC271, 0x24052000, 0, 0x50)
        struct.pack_into("<5I", raw, 216, 384, 1024, 1536, 512, 256)
        struct.pack_into("<5I", raw, 236, 183, 912, 700, 300, 180)
        struct.pack_into("<5I", raw, 256, 4, 3, 2, 1, 0)
        raw[276:282] = b"port.c"
        raw[340:345] = b"Input"
        struct.pack_into("<I", raw, 356, 1)
        result = decode(raw)
        self.assertEqual((result["cpuid"], result["msp_guard"]), (0x411FC271, 1))
        self.assertEqual(result["stack_words"]["Storage"], 1536)
        self.assertEqual(result["high_water"]["Graphics"], 912)
        self.assertEqual(result["priority"]["Input"], 4)
        self.assertEqual((result["assert_file"], result["overflow_task"]), ("port.c", "Input"))
        with self.assertRaises(ValueError):
            decode(raw[:-1])
        raw[4] = 2
        with self.assertRaises(ValueError):
            decode(raw)


if __name__ == "__main__":
    unittest.main()
