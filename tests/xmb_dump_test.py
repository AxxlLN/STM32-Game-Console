import struct
import unittest

from decode_xmb_dump import decode


class DiagnosticTest(unittest.TestCase):
    def test_abi(self):
        data = struct.pack("<12IQ2IQ", 0x31424D58, 1, 72, 1, 33, 32, 30, 3,
                           14_400_000, 17_600_000, 2, 1, 480_000_000, 10, 0x0203011b, 160_000_000)
        self.assertEqual(len(data), 72)
        self.assertEqual(decode(data)["fps"], 30)
        self.assertEqual(decode(data)["integrity"], 3)
        self.assertEqual(decode(data)["navigation_fps"], 30)
        self.assertEqual(decode(data)["rtc_valid"], 1)
        self.assertEqual(decode(data)["clock_left"], 1)
        self.assertEqual(decode(data)["wallpaper_ready"], 1)
        self.assertEqual(decode(data)["language"], 1)
        self.assertEqual(decode(data)["theme"], 3)
        self.assertEqual(decode(data)["overlay"], 2)
        continued = bytearray(data)
        struct.pack_into("<I", continued, 60, 0x0203011b | 4 << 5 | 13 << 9 | 5 << 26)
        self.assertEqual(decode(continued)["prefs_status"], "saved")
        self.assertEqual(decode(continued)["prefs_result"], 13)
        self.assertEqual(decode(continued)["rtc_status"], "valid")
        for bad in (data[:-1], bytes(72)):
            with self.assertRaises(ValueError):
                decode(bad)


if __name__ == "__main__":
    unittest.main()
