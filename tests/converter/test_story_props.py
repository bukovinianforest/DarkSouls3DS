"""story_props: which models a story scene needs, piece motion; synthetic .dst data, no game files."""
import math
import struct
import zlib

from dsconv import formats as F
from dsconv import story_props as P


def dst(scene, cuts):
    """cuts: [(cut id, map, [(part, kind, map, [(x, y, z, qx, qy, qz, qw), ...])])] -> version 2 bytes (no bones)."""
    data, props, cut_rows = bytearray(), [], []
    for cid, cmap, plist in cuts:
        first = len(props)
        for part, kind, pmap, roots in plist:
            offset = len(data)
            for r in roots:
                data += struct.pack("<3f4h", *r[:3], *(round(v * 32767) for v in r[3:]))
            props.append((part.encode(), b"", -1, pmap, kind, 0, 0, len(roots), 30.0, 0, offset))
        cut_rows.append((cid, 1.0, 0, 0, 0, 0, first, len(plist), 0, cmap, 0, 0, 0, 0))
    body = b"".join(F.STORY_CUT.pack(*c) for c in cut_rows) + b"".join(F.STORY_PROP.pack(*p) for p in props) + bytes(data)
    head = F.STORY_HEADER.pack(b"DST1", F.STORY_VERSION, len(cut_rows), 0, 0, len(props), 0, scene, len(data), 0,
                               zlib.crc32(body) & 0xFFFFFFFF, 0, 0, 0)
    return head + body


I = (0, 0, 0, 0, 0, 0, 1)
TURNED = (0, 0, 0, 0, 0, math.sin(math.radians(30)), math.cos(math.radians(30)))   # 60 degrees about z


def sample():
    return dst(100105, [
        (20, 1001, [("o1303", F.STORY_PROP_OBJECT, 1001, [I, I]),
                    ("o1950_0000", F.STORY_PROP_OBJECT, 1500, [I, I]),
                    ("A10B01_o4550_0000", F.STORY_PROP_OBJECT, 1001, [I, I]),
                    ("m1410B0", F.STORY_PROP_PIECE, 1001, [I, (0.0, 0.5, 0.0, *I[3:])]),
                    ("m2100B0", F.STORY_PROP_PIECE, 1001, [I, (0.1, 0.0, 0.0, *I[3:])]),
                    ("m2101B0", F.STORY_PROP_PIECE, 1001, [I, TURNED])]),
        (30, 1001, [("o1303", F.STORY_PROP_OBJECT, 1001, [I])]),
    ])


def test_parse_roundtrip():
    s = P.parse(sample())
    assert s["scene"] == 100105 and [c["cut"] for c in s["cuts"]] == [20, 30]
    assert [p["part"] for p in s["cuts"][0]["props"]][:2] == ["o1303", "o1950_0000"]
    assert s["cuts"][0]["props"][3]["roots"][1][1] == 0.5
    assert abs(s["cuts"][0]["props"][5]["roots"][1][5] - math.sin(math.radians(30))) < 1e-3


def test_parse_rejects_corruption():
    bad = bytearray(sample())
    bad[-1] ^= 1
    try:
        P.parse(bytes(bad))
    except ValueError:
        return
    raise AssertionError("checksum not checked")


def test_model_names():
    assert P.model_of("o1190_0000") == "o1190" and P.model_of("A10B01_o1950_0000") == "o1950"
    assert P.model_of("m1410B0") is None and P.map_name(1001) == "m10_01_00_00" and P.map_name(1500) == "m15_00_00_00"


def test_needed_skips_loaded_and_pieces():
    s = P.parse(sample())
    need = P.needed([s], {"o4550"})
    assert sorted(need) == ["o1303", "o1950"]
    assert need["o1303"]["scenes"] == {100105} and need["o1950"]["maps"] == {1500}
    assert P.needed([s], {"o1303", "o1950", "o4550"}) == {}


def test_piece_motion():
    m = P.piece_motion(P.parse(sample()))
    assert set(m) == {"m1410B0", "m2100B0", "m2101B0"}
    assert abs(m["m1410B0"]["move"] - 0.5) < 1e-6 and P.mover(m["m1410B0"])
    assert not P.mover(m["m2100B0"])
    assert abs(m["m2101B0"]["turn"] - 60) < 0.1 and P.mover(m["m2101B0"]) and m["m2101B0"]["cuts"] == [20]


def test_convert_lists_missing_without_exporting(tmp_path, monkeypatch):
    (tmp_path / "objs" / "o1303").mkdir(parents=True)
    done = []
    monkeypatch.setattr(P, "export_model", lambda game, model, maps, dest, conv: done.append((model, sorted(maps), dest.name)) or
                        dict(model=model, dsa=1, textures=2, files=[]))
    r = P.convert(tmp_path, "m10_01_00_00", tmp_path, [sample()], converter=object())
    assert [d[0] for d in done] == ["o1950", "o4550"] and done[0][1] == [1500]
    assert sorted(r["models"]) == ["o1950", "o4550"] and not r["failed"]
