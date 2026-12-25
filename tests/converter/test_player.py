"""Player model (converter --player): the starting class's equipment, armor rows to part binders, the
outfit's hidden sub-meshes, the face under the helm, the held weapon and shield, and the converted
c0000 (Knight) of the gameplay set."""
import pytest
import os
from pathlib import Path

from conftest import ROOT
from dsconv import formats as F
from dsconv import player as PL

GAMEPLAY_CHARS = ROOT / "assets" / "generated" / "gameplay" / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / \
    "m18_01_00_00" / "chars"

GAMEPLAY_CHARS = Path(os.environ.get("DS_PLAYER_CHARS", str(GAMEPLAY_CHARS)))


def row(category, model_id, hides=()):
    r = {"equipModelCategory": category, "equipModelId": model_id}
    r.update({f"invisibleFlag{k:02d}": int(k in hides) for k in range(48)})
    return r


def test_parse_player():
    assert PL.parse_player("knight") == ("class", 3001) and PL.parse_player(" Knight ") == ("class", 3001)
    assert PL.DEFAULT_PLAYER == PL.parse_player("knight")
    assert PL.parse_player("class:3002") == ("class", 3002)
    assert PL.parse_player("1, 2,3") == ("armor", (1, 2, 3)) and PL.parse_player("") == ()


def test_conversion_options_default_to_knight(tmp_path):
    from dsconv.pipeline import Options
    from dsconv.profiles import get_profile

    opts = Options(tmp_path, "m18_01_00_00", "sdmc:/", get_profile("low"), tmp_path, tmp_path, tmp_path)
    assert opts.player == PL.parse_player("knight")


def test_resolve_equipment_and_weapons(tmp_path):
    from types import SimpleNamespace
    init = {3001: {"equip_Wep_Right": 202000, "equip_Wep_Left": 1452000, "equip_Helm": 390000, "equip_Armer": 391000,
                   "equip_Gaunt": -1, "equip_Leg": 393000}}
    tables = {"CharaInitParam": SimpleNamespace(rows=init)}
    armor, weapons = PL.resolve_equipment(tables, ("class", 3001))
    assert armor == (390000, 391000, 393000) and weapons == [(202000, "R_Weapon"), (1452000, "L_Weapon")]
    assert PL.resolve_equipment(tables, ("armor", (1, 2))) == ((1, 2), []) and PL.resolve_equipment(tables, ()) == ((), [])
    with pytest.raises(ValueError, match="no CharaInitParam row"):
        PL.resolve_equipment(tables, ("class", 9))
    (tmp_path / "WP_A_0204.partsbnd.dcx").write_bytes(b"")
    rows = {202000: {"equipModelId": 204}, 1452000: {"equipModelId": 1513}}
    parts, report = PL.weapon_parts(rows, [(202005, "R_Weapon")], tmp_path)   # +5 falls back to the base row
    assert parts == [("WP_A_0204", "R_Weapon")] and report[0]["weapon"] == 202005
    with pytest.raises(ValueError, match="WP_A_1513"):
        PL.weapon_parts(rows, [(1452000, "L_Weapon")], tmp_path)
    with pytest.raises(ValueError, match="no EquipParamWeapon row"):
        PL.weapon_parts(rows, [(7, "R_Weapon")], tmp_path)


def test_armor_parts(tmp_path):
    for name in ("HD_A_0100", "LG_M_0100", "LG_F_0100", "BD_A_0200", "BD_M_0200"):
        (tmp_path / f"{name}.partsbnd.dcx").write_bytes(b"")
    rows = {1: row(5, 100, (1, 4)), 2: row(6, 100, (35,)), 3: row(2, 200), 4: row(3, 100), 5: row(1, 300)}
    names, hidden, report = PL.armor_parts(rows, (1, 2, 3), tmp_path)
    assert names == ["HD_A_0100", "LG_M_0100", "BD_A_0200"]  # unisex first, else the male model
    assert hidden == {1, 4, 35} and report[0] == {"armor": 1, "part": "HD_A_0100", "slot": 1, "hides": [1, 4]}
    with pytest.raises(ValueError, match="no EquipParamProtector row"):
        PL.armor_parts(rows, (9,), tmp_path)
    with pytest.raises(ValueError, match="not a body part"):
        PL.armor_parts(rows, (4,), tmp_path)
    with pytest.raises(ValueError, match="AM_A/M_0300"):
        PL.armor_parts(rows, (5,), tmp_path)


def test_knight_armor_rows(game_dir):
    from dsconv import gameparam as GP
    tables, _ = GP.scan_gameparam(game_dir)
    armor, weapons = PL.resolve_equipment(tables, PL.parse_player("knight"))
    assert armor == (390000, 391000, 392000, 393000) and weapons == [(202000, "R_Weapon"), (1452000, "L_Weapon")]
    parts, _ = PL.weapon_parts(tables["EquipParamWeapon"].rows, weapons, game_dir / "parts")
    assert parts == [("WP_A_0204", "R_Weapon"), ("WP_A_1513", "L_Weapon")]   # Broadsword, Tower Kite Shield
    names, hidden, _ = PL.armor_parts(tables["EquipParamProtector"].rows, armor, game_dir / "parts")
    assert names == ["HD_A_9550", "BD_A_9550", "AM_A_9550", "LG_M_9550"]
    assert 1 in hidden and 35 in hidden
    assert all((game_dir / "parts" / f"{n}.partsbnd.dcx").exists() for n in PL.BASE_PARTS)
    assert len(PL.shared_body_tpfs(game_dir)) >= 2  # Common_Body.tpf, FaceGen's facegen.tpf


def test_converted_knight():
    path = GAMEPLAY_CHARS / "c0000" / "c0000.dsa"
    if not path.exists():
        pytest.skip("gameplay set not converted with --player knight")
    from dsconv.validate import validate_character_bytes
    data = path.read_bytes()
    assert validate_character_bytes(data, path.parent)["errors"] == []
    c = F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION)
    info = c.section("INFO", F.CHAR_INFO)[0]
    assert info[1] == 80                                   # the c0000 skeleton
    mn, mx = info[3:6], info[6:9]
    assert 1.6 < mx[1] - mn[1] < 2.2 and mn[1] > -0.1      # a standing figure on its feet
    textures = {r[0].split(b"\0")[0].decode() for r in c.section("TEXT", F.TEXTURE_ENTRY)}
    assert all(any(t.startswith(p) for t in textures) for p in ("hd_a_9550", "bd_a_9550", "am_a_9550", "lg_m_9550"))
    # the face under the helm: back of the head (skin from Common_Body.tpf) and the FaceGen face with its
    # original diffuse instead of the 16 x 16 runtime placeholder; the waist skin patch too
    assert {"fc_m_face", "fg_m_face_org_d", "bd_m_body"} <= textures and "fg_face_gen" not in textures
    assert {"wp_a_0204", "wp_a_1513"} <= textures                           # the Broadsword and the shield
    sizes = {r[0].split(b"\0")[0].decode(): (r[1], r[2]) for r in c.section("TEXT", F.TEXTURE_ENTRY)}
    assert min(sizes["fg_m_face_org_d"]) >= PL.PLAYER_MIN_TEXTURE_PX
    ids = [a[0] for a in c.section("ANIM", F.CHAR_ANIM)]
    # Runtime binds clips by source ID; appended clips need not reorder an existing asset.
    expected = set(PL.PLAYER_ANIMS)
    # The accepted crow-return bundle appends all three original nest motions;
    # a fresh player-only conversion has none. Reject arbitrary/partial extras.
    crow = {7815, 7816, 7817}
    if set(ids) & crow:
        expected |= crow
    # Phase2.7 appends only the original chest action and complete slide family.
    # They remain optional for a fresh base-only player conversion.
    if 7521 in ids:
        expected.add(7521)
    slides = {7000, 7001, 7002, 7005}
    if set(ids) & slides:
        expected |= slides
    assert len(ids) == len(set(ids)) and set(ids) == expected
    soul = c.section("ANIM",F.CHAR_ANIM)[ids.index(7501)]
    assert any(e[0]==65 and e[1]==pytest.approx(57/30)
               for e in c.section("EVNT",F.TAE_EVENT)[soul[7]:soul[7]+soul[8]])
    rmix = c.section("RMIX", F.CHAR_ROOT_MOTION)
    assert rmix[ids.index(700)][1] > 1                     # the forward roll keeps its motion
    assert len(c.section("INST", F.CHAR_INSTANCE)) == 0    # player only, no MSB instances


def test_converted_knight_attacks():
    path = GAMEPLAY_CHARS / "c0000" / "c0000.dsa"
    if not path.exists():
        pytest.skip("gameplay set not converted with --player knight")
    import struct
    import zlib
    from dsconv.validate import validate_character_bytes
    data = path.read_bytes()
    c = F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION)
    anims = c.section("ANIM", F.CHAR_ANIM)
    events = c.section("EVNT", F.TAE_EVENT)
    # Class clips live in the a23 pack next to c0000 (weapon-class packs, stage 1).
    pack = F.read_container((path.parent / "wp_a23.dsa").read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
    assert 233000 not in {a[0] for a in anims}
    light = next(a for a in pack.section("ANIM", F.CHAR_ANIM) if a[0] == 233000)
    pack_events = pack.section("EVNT", F.TAE_EVENT)
    windows = [(round(e[1], 2), round(e[2], 2)) for e in pack_events[light[7]:light[7] + light[8]] if e[0] == 1]
    assert windows == [(0.53, 0.67)]          # from a23.tae, not the first TAE of the binder
    idle = next(a for a in anims if a[0] == 0)
    assert any(e[0] == 130 for e in events[idle[7]:idle[7] + idle[8]])   # a00 clips keep their own events
    volumes = c.section("HITV", F.CHAR_HIT_VOLUME)
    # The current Knight bundle carries the three supported swords, not one.
    names = [v[-1].split(b"\0")[0] for v in volumes]
    assert len(names) == len(set(names))
    assert {b"WP_A_0204",b"WP_A_0200",b"WP_A_0201"} <= set(names)
    bone, _flags, *pts, radius, name = volumes[names.index(b"WP_A_0204")]
    bones = c.section("BONE", F.CHAR_BONE)
    assert bones[bone][-1].split(b"\0")[0] == b"R_Weapon" and name.split(b"\0")[0] == b"WP_A_0204"
    import math
    assert 0.6 < math.dist(pts[:3], pts[3:]) < 0.75 and 0.05 < radius < 0.3
    bad = bytearray(data)
    off = c.sections["HITV"][0]
    struct.pack_into("<H", bad, off, 4000)
    hdr = list(F.FILE_HEADER.unpack_from(bad, 0))
    hdr[7] = zlib.crc32(bytes(bad[F.FILE_HEADER.size:hdr[6]])) & 0xFFFFFFFF
    F.FILE_HEADER.pack_into(bad, 0, *hdr)
    assert any("hit volume" in e for e in validate_character_bytes(bytes(bad), path.parent)["errors"])
