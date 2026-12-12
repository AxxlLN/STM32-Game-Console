from decode_game_dump import RECORD, decode, render

data = RECORD.pack(0x314D4147, 1, 68, 4, 2, 1, 0, 0, 0x2405D005, 1500,
                   16, 32000, 31250, 0, 4, 0x20, 0)
lines = list(render(decode(data)))
assert "state=RUNNING" in lines
assert "entry=0x2405d005" in lines
assert "game_log=0x00000020" in lines
for invalid in (data[:-1], bytes(68)):
    try:
        decode(invalid)
    except ValueError:
        pass
    else:
        raise AssertionError("accepted invalid game record")
