"""Source lighting converter (dsconv/lighting_converter.py): layout parity with src/lighting/lighting_types.h,
the direction convention, the L1 maths, record conversion and the lighting.dsl container."""
import re
import struct

import numpy as np
import pytest

from conftest import ROOT
from dsconv import formats as F
from dsconv import lighting_converter as LC

TYPES = (ROOT / "src" / "lighting" / "lighting_types.h").read_text()
GAMEPLAY_MAP = ROOT / "assets" / "generated" / "gameplay" / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / \
    "m18_01_00_00"


@pytest.mark.parametrize("cname,pystruct", [
    ("LightingInfo", LC.LIGHT_INFO), ("LightZone", LC.LIGHT_ZONE), ("CharLightRecord", LC.CHAR_LIGHT),
    ("FogRecord", LC.FOG_RECORD), ("PointLightRecord", LC.POINT_LIGHT),
])
def test_struct_sizes_match_cpp_static_asserts(cname, pystruct):
    m = re.search(rf"static_assert\(sizeof\({cname}\) == (\d+)", TYPES)
    assert m, f"no static_assert for {cname}"
    assert pystruct.size == int(m.group(1))


def test_constants_match_cpp():
    assert "kLightingVersion = 1;" in TYPES and LC.LIGHTING_VERSION == 1
    assert "dsf::fourcc('D', 'S', 'L', '1')" in TYPES and LC.LIGHTING_MAGIC == F.fourcc("DSL1")
    assert "kNoRecord = 0xFFFF;" in TYPES and LC.NO_RECORD == 0xFFFF
    for tag in ("LINF", "LZON", "LCHR", "LFOG", "LPNT"):
        assert "dsf::fourcc('" + "', '".join(tag) + "')" in TYPES


# ---------------------------------------------------------------------------------------------- maths

def test_direction_convention():
    # Positive degRotX: the light travels downwards, so it comes from above.
    assert np.allclose(LC.direction_to_light(90, 0), [0, 1, 0])
    assert np.allclose(LC.direction_to_light(-90, 0), [0, -1, 0])
    # rot 0: travels along game +Z, comes from game -Z = runtime +Z (runtime mirrors Z).
    assert np.allclose(LC.direction_to_light(0, 0), [0, 0, 1])
    assert np.allclose(LC.direction_to_light(0, 90), [-1, 0, 0])
    # The 500 % key light of every asylum character row: from above.
    key = LC.direction_to_light(60, -150)
    assert np.allclose(key, [0.25, np.sqrt(3) / 2, -np.sqrt(3) / 4])
    rng = np.random.default_rng(1)
    for rx, ry in rng.uniform(-180, 180, size=(50, 2)):
        assert abs(np.linalg.norm(LC.direction_to_light(rx, ry)) - 1) < 1e-12


def _fibonacci(n):
    i = np.arange(n) + 0.5
    y = 1 - 2 * i / n
    r = np.sqrt(1 - y * y)
    phi = np.pi * (1 + 5 ** 0.5) * i
    return np.stack([r * np.cos(phi), y, r * np.sin(phi)], axis=1)


def _eval(sh, n):
    return n @ sh[:, :3].T + sh[:, 3]


def test_l1_directional_is_least_squares_fit_of_clamped_cosine():
    to_light = LC.direction_to_light(35, 70)
    sh = np.zeros((3, 4))
    LC.l1_add_directional(sh, np.array([1.0, 2.0, 0.5]), to_light)
    n = _fibonacci(40000)
    basis = np.concatenate([n, np.ones((len(n), 1))], axis=1)
    target = np.maximum(n @ to_light, 0)
    fit, *_ = np.linalg.lstsq(basis, target, rcond=None)
    assert np.allclose(fit[:3], 0.5 * to_light, atol=2e-3) and abs(fit[3] - 0.25) < 2e-3
    assert np.allclose(sh[1], 2.0 * np.array([*(0.5 * to_light), 0.25]))


def test_l1_hemisphere_is_exact():
    top, bottom = np.array([0.5, 0.4, 0.3]), np.array([0.1, 0.1, 0.2])
    sh = np.zeros((3, 4))
    LC.l1_add_hemisphere(sh, top, bottom)
    n = _fibonacci(500)
    want = bottom + (top - bottom) * (0.5 + 0.5 * n[:, 1:2])  # lerp(bottom, top, 0.5 + 0.5 n.y)
    assert np.allclose(_eval(sh, n), want)


def test_key_index_strongest_lowest_on_ties():
    def row(*levels):
        return LC.LightRow(1, "r", [LC.DirLight(0, 0, np.full(3, v)) for v in levels], np.zeros(3), np.zeros(3),
                           np.zeros(3), 0)
    assert LC.key_index(row(1.0, 5.0, 2.0)) == 1
    assert LC.key_index(row(3.0, 3.0, 1.0)) == 0


# ------------------------------------------------------------------------------------------ conversion

def _source():
    src = LC.SourceLighting()
    dirs = [LC.DirLight(-80, 110, np.full(3, 1.0)), LC.DirLight(60, -150, np.full(3, 5.0)),
            LC.DirLight(70, 0, np.full(3, 2.0))]
    src.lights[33] = LC.LightRow(33, "cell", dirs, np.full(3, 0.5), np.full(3, 0.1), np.full(3, 1.5), 510)
    src.lights[35] = LC.LightRow(35, "church", dirs, np.full(3, 0.6), np.full(3, 0.3), np.full(3, 0.8), 510)
    src.fogs[20] = LC.FogRow(20, "interior", -20.0, 300.0, 1.0, np.full(3, 0.1961))
    src.fogs[23] = LC.FogRow(23, "church", 10.0, 60.0, 0.2, np.full(3, 0.9))
    src.fogs[30] = LC.FogRow(30, "off", 10.0, 60.0, 0.0, np.full(3, 0.5))
    src.fogs[40] = LC.FogRow(40, "loud", 10.0, 60.0, 1.7, np.full(3, 50.0))
    src.points[15] = LC.PointRow(15, "torch", 0.5, 3.5, np.array([1.8, 1.0588, 0.7059]))
    src.points[16] = LC.PointRow(16, "bad", 4.0, 2.0, np.ones(3))
    return src


def _envs():
    coeffs = {0: np.tile([0.0, 0.1, 0.0, 0.4], (3, 1)), 28: np.tile([0.0, 0.0, 0.0, 0.8], (3, 1))}
    return LC.EnvTable([0, 28], coeffs, {0: np.full(3, 0.4), 28: np.full(3, 0.8)}, 1.25)


def _zones():
    Z = LC.ZoneSource
    return [Z("h0000B1", 33, 20, 20, 20, 0), Z("h0001B1", 33, 20, 20, 20, 0), Z("h0005B1", 35, 23, 20, 20, 28),
            Z("h0011B1", 35, 30, 20, 20, None), Z("h0070B1", 0, 0, 0, 0, None), Z("h0099B1", 99, 98, 0, 0, None),
            Z("h0400B1", -1, 40, 0, 0, None)]


def _events():
    E = LC.LightEvent
    return [E(0, "torch_00", 15, np.array([1.0, 2.0, 3.0]), "h0001B1"), E(1, "off", -1, np.zeros(3), None),
            E(2, "missing", 77, np.zeros(3), None), E(3, "bad fade", 16, np.zeros(3), None)]


def test_convert_records():
    src, envs = _source(), _envs()
    c = LC.convert("m18_01_00_00", src, _zones(), _events(), envs, exposure=0.12, piece_fog_ids={20, 30})
    s = 0.12
    # Character records: one per distinct row, in first-use order.
    assert [r[0] for r in c.char_lights] == [33, 35]
    row, sh, env_scale, key_dir, key_rgb = c.char_lights[0]
    want = np.zeros((3, 4))
    LC.l1_add_hemisphere(want, src.lights[33].top, src.lights[33].bottom)
    for i in (0, 2):  # every directional except the key (index 1, 500 %)
        d = src.lights[33].dirs[i]
        LC.l1_add_directional(want, d.rgb, LC.direction_to_light(d.rot_x, d.rot_y))
    assert np.allclose(sh, want * s)
    assert np.allclose(env_scale, 1.5 * s / (0.5 * envs.gain))
    assert np.allclose(key_dir, LC.direction_to_light(60, -150)) and np.allclose(key_rgb, 5.0 * s)
    # Zones: shared records; light 0/-1 = none (no warning); missing rows warn.
    names = [z[0] for z in c.zones]
    zone = dict(zip(names, c.zones))
    assert zone["h0000B1"][1] == zone["h0001B1"][1] == 0 and zone["h0005B1"][1] == 1
    assert zone["h0070B1"][1:4] == (LC.NO_RECORD, LC.NO_RECORD, LC.NO_RECORD) and zone["h0070B1"][8] == 0
    assert zone["h0099B1"][1] == LC.NO_RECORD and zone["h0400B1"][1] == LC.NO_RECORD
    assert "LightBank row 99 missing" in c.report["warnings"] and "FogBank row 98 missing" in c.report["warnings"]
    # Fog: world fog only for rows map pieces use (20, 30), the character fog always.
    assert zone["h0000B1"][3] == zone["h0000B1"][2] != LC.NO_RECORD
    assert zone["h0005B1"][2] != LC.NO_RECORD and zone["h0005B1"][3] == LC.NO_RECORD
    assert zone["h0000B1"][8] == LC.ZONE_HAS_LIGHT | LC.ZONE_HAS_FOG | LC.ZONE_HAS_WORLD_FOG
    assert zone["h0005B1"][8] == LC.ZONE_HAS_LIGHT | LC.ZONE_HAS_FOG
    fogs = {f[0]: f for f in c.fogs}
    assert fogs[20][1:4] == (-20.0, 300.0, 1.0) and fogs[20][5] == LC.FOG_ACTIVE
    assert np.allclose(fogs[20][4], 2 * s * 0.1961)
    assert fogs[23][3] == pytest.approx(0.2) and fogs[23][5] == LC.FOG_ACTIVE
    assert fogs[30][5] == 0  # strength 0: no fog
    assert fogs[40][3] == 1.0 and np.all(fogs[40][4] == 1.0)  # clamped
    # Point lights: disabled (-1), missing and bad rows are skipped and reported.
    assert len(c.points) == 1
    pos, rgb, fb, fe, prow, idx, _, name = c.points[0]
    assert np.allclose(pos, [1, 2, 3]) and np.allclose(rgb, np.array([1.8, 1.0588, 0.7059]) * s)
    assert (fb, fe, prow, idx, name) == (0.5, 3.5, 15, 0, "torch_00")
    skipped = [p for p in c.report["point_lights"] if "skipped" in p]
    assert [p["name"] for p in skipped] == ["off", "missing", "bad fade"]
    assert sum("light event" in w for w in c.report["warnings"]) == 2  # disabled lights are not a warning
    assert c.report["counts"] == {"zones": 7, "char_lights": 2, "fogs": 4, "point_lights": 1, "light_events": 4, "tone_bindings": 0}


def test_cast_light_takes_the_floor_row_plus_thirty():
    src = _source()
    src.points[50] = LC.PointRow(50, "by the caster", 1.0, 6.0, np.array([2.0, 1.0, 0.5]))   # the zones' row 20
    src.points[51] = LC.PointRow(51, "of no floor", 1.0, 6.0, np.ones(3))
    c = LC.convert("m18_01_00_00", src, _zones(), _events(), _envs(), exposure=0.12, piece_fog_ids={20, 30})
    assert [(lamp[4], lamp[2], lamp[3]) for lamp in c.lamps] == [(50, 1.0, 6.0)]
    assert np.allclose(c.lamps[0][1], np.array([2.0, 1.0, 0.5]) * 0.12)
    back = LC.read_file(LC.build_file(c))
    assert len(back["lamps"]) == 1 and len(back["points"]) == 1
    assert LC.read_file(_file())["lamps"] == []


def test_world_fog_without_piece_ids_uses_every_collision_fog():
    c = LC.convert("m", _source(), _zones(), [], _envs(), exposure=0.1)
    zone = {z[0]: z for z in c.zones}
    assert zone["h0005B1"][3] == zone["h0005B1"][2] != LC.NO_RECORD


def test_calibration_keeps_the_mean_brightness():
    src, envs, zones = _source(), _envs(), _zones()
    s, info = LC.calibrate_exposure(zones, src, envs)
    old = new = 0.0
    for z in zones:
        if z.light_id > 0 and z.light_id in src.lights:
            cube = envs.mean_of(z.env_id)
            old += float((0.5 * envs.gain * cube).mean())
            new += float(LC.source_mean(src.lights[z.light_id], cube).mean())
    assert s * new == pytest.approx(old) and info["collisions"] == 4
    c = LC.convert("m", src, zones, [], envs)
    assert c.exposure == pytest.approx(s) and c.report["calibration"]["exposure"] == pytest.approx(s)
    with pytest.raises(LC.LightingError):
        LC.calibrate_exposure([LC.ZoneSource("h", 0, 0, 0, 0, None)], src, envs)
    for bad in (0.0, -1.0, float("nan")):
        with pytest.raises(LC.LightingError):
            LC.convert("m", src, zones, [], envs, exposure=bad)


def test_tone_map_exposure_for_listed_maps_only():
    src, envs, zones = _source(), _envs(), _zones()
    for z in zones:
        z.tonemap_id = 7
    def exposure(key, low, high):
        src.tonemaps = {7: {"name": "", "gray_key": key, "min_adapted": low, "max_adapted": high}}
        return LC.tone_map_exposure(zones, src, envs)
    # A pinned adaptation makes the exposure a plain key / luminance, shown through pow 1/2.2.
    assert exposure(0.2, 0.1, 0.1) == pytest.approx(2 ** (1 / 2.2) * exposure(0.1, 0.1, 0.1))
    assert exposure(0.2, 0.2, 0.2) == pytest.approx(exposure(0.1, 0.1, 0.1))
    s, listed = exposure(0.2, 0.1, 0.1), next(iter(LC.TONE_MAP_EXPOSURE_MAPS))
    c = LC.convert(listed, src, zones, [], envs)
    calibrated = LC.calibrate_exposure(zones, src, envs)[0]
    assert c.exposure == pytest.approx(s) and c.report["calibration"]["replaced_exposure"] == pytest.approx(calibrated)
    assert LC.convert("m", src, zones, [], envs).exposure == pytest.approx(calibrated)
    assert LC.convert(listed, src, zones, [], envs, exposure=0.12).exposure == pytest.approx(0.12)
    src.tonemaps = {}
    with pytest.raises(LC.LightingError):
        LC.tone_map_exposure(zones, src, envs)


def test_fog_under_a_roof_is_as_bright_as_the_game_lets_it_get():
    enclosed = next(iter(LC.ENCLOSED_MAPS))
    plain, dark = (LC.convert(m, _source(), _zones(), [], _envs(), exposure=0.1) for m in ("m", enclosed))
    for a, b in zip(plain.fogs, dark.fogs):
        assert a[:4] == b[:4] and b[5] == LC.FOG_ACTIVE  # also strength 0: only the wall, in the row's colour
        assert np.allclose(b[4], a[4] * (a[3] or 1.0))


def test_missing_env_maps_use_the_pipeline_fallback():
    # No GI_EnvM cubes: every env id falls back to the scene converter's flat ambient, and the file is
    # still complete and valid (the LightBank envDif texture ids are never read).
    envs = LC.env_table_from({}, 0.3)
    assert envs.ids == [] and envs.index(28) == 0 and np.allclose(envs.mean_of(28), 0.6)
    c = LC.convert("m", _source(), _zones(), _events(), envs)
    assert np.isfinite(c.exposure) and c.exposure > 0 and c.report["calibration"]["collisions"] == 4
    for _, sh, env_scale, key_dir, key_rgb in c.char_lights:
        assert all(np.all(np.isfinite(a)) for a in (sh, env_scale, key_dir, key_rgb))
    assert len(LC.read_file(LC.build_file(c))["zones"]) == 7


# ---------------------------------------------------------------------------------------------- file

def _file():
    return LC.build_file(LC.convert("m18_01_00_00", _source(), _zones(), _events(), _envs(), exposure=0.12,
                                    piece_fog_ids={20}))


def test_file_round_trip():
    blob = _file()
    assert len(blob) % 4 == 0
    r = LC.read_file(blob)
    info = r["info"]
    assert info[0].rstrip(b"\0") == b"m18_01_00_00" and info[1] == pytest.approx(0.12)
    assert info[3:7] == (7, 2, 4, 1)  # zone, character light, fog, point counts
    assert info[7] == LC.BLEND_SECONDS and info[8] == info[9] == LC.NO_DEFAULT
    assert info[10] == LC.MAX_POINT_LIGHTS and info[11] == LC.FOG_TAIL_FRACTION
    assert [z[0].rstrip(b"\0") for z in r["zones"]][:3] == [b"h0000B1", b"h0001B1", b"h0005B1"]
    ch = r["char_lights"][0]
    assert ch[0] == 33 and np.allclose(ch[16:19], LC.direction_to_light(60, -150), atol=1e-6)
    assert r["points"][0][-1].rstrip(b"\0") == b"torch_00"
    assert _file() == blob  # deterministic


def test_file_damage_is_refused():
    blob = bytearray(_file())
    with pytest.raises(F.FormatError):
        LC.read_file(bytes(blob[:20]))
    with pytest.raises(F.FormatError):
        LC.read_file(bytes(blob[:-4]))
    bad = bytearray(blob)
    bad[200] ^= 1
    with pytest.raises(F.FormatError, match="CRC"):
        LC.read_file(bytes(bad))
    bad = bytearray(blob)
    struct.pack_into("<H", bad, 4, 2)
    with pytest.raises(F.FormatError, match="version"):
        LC.read_file(bytes(bad))
    bad = bytearray(blob)
    struct.pack_into("<I", bad, 0, F.fourcc("DSM1"))
    with pytest.raises(F.FormatError, match="magic"):
        LC.read_file(bytes(bad))


def test_rejected_gamma2_asset_policy_is_not_silently_loaded():
    import zlib
    blob=bytearray(_file());h=list(F.FILE_HEADER.unpack_from(blob))
    for i in range(h[4]):
        tag,offset,size,count=F.SECTION_ENTRY.unpack_from(blob,h[5]+i*F.SECTION_ENTRY.size)
        if tag==F.fourcc('LINF'):
            struct.pack_into('<I',blob,offset+LC.LIGHT_INFO.size-20,1)
            break
    else:raise AssertionError('test lighting fixture has no LINF')
    h[7]=zlib.crc32(blob[h[2]:h[6]])&0xffffffff;F.FILE_HEADER.pack_into(blob,0,*h)
    with pytest.raises(F.FormatError,match='unsupported display-lighting'):
        LC.read_file(bytes(blob))


# ------------------------------------------------------------------------------------------ real data

def test_real_asylum(game_dir, tmp_path):
    scene = GAMEPLAY_MAP / "scene.dsm"
    coll = GAMEPLAY_MAP / "collision.dsc"
    rep = LC.convert_map(game_dir, "m18_01_00_00", tmp_path, scene if scene.exists() else None,
                         coll if coll.exists() else None)
    # LWRL adds the previously lost map-piece/object rows to the shared record
    # tables; the original collision-zone selection must remain unchanged.
    from soulstruct.darksouls1r.maps import MSB
    msb=MSB.from_path(game_dir/'map/MapStudio/m18_01_00_00.msb')
    src=LC.load_draw_params(LC.draw_param_path(game_dir,'m18_01_00_00'))
    collision_lights={int(p.ambient_light_id) for p in msb.collisions if int(p.ambient_light_id)>0}
    world_lights={int(p.ambient_light_id) for p in [*msb.map_pieces,*msb.objects] if int(p.ambient_light_id)>=0}
    fogs={int(p.fog_id) for p in [*msb.collisions,*msb.map_pieces,*msb.objects] if int(p.fog_id)>0}
    assert rep['counts']==dict(zones=48,char_lights=len((collision_lights|world_lights)&src.lights.keys()),
                              fogs=len(fogs&src.fogs.keys()),point_lights=30,light_events=32,
                              world_parts=len(msb.map_pieces)+len(msb.objects),tone_bindings=48)
    assert rep["warnings"] == []
    assert rep.get("scene_env_check", []) == [] and rep.get("collision_name_check", []) == []
    zone = {z["collision"]: z for z in rep["zones"]}
    assert (zone["h0000B1"]["light"], zone["h0000B1"]["fog"]) == (33, 20)    # first cell
    assert (zone["h0500B1"]["light"], zone["h0500B1"]["fog"]) == (35, 23)    # church
    assert zone["h0011B1"]["fog"] == 35 and zone["h0011B1"]["world_fog_record"] is None
    rows = {c["row"]: c for c in rep["char_lights"]}
    assert all(rows[i]["key"]["rot"] == [60.0, -150.0] and rows[i]["key"]["rgb_source"] == [5.0, 5.0, 5.0] for i in collision_lights)
    world={z['part']:z for z in rep['world_parts']}
    for p in [*msb.map_pieces,*msb.objects]:
        assert world[p.name]['light']==int(p.ambient_light_id)
        assert world[p.name]['fog']==int(p.fog_id)
    torch = next(p for p in rep["point_lights"] if p["name"] == "松明_00")
    assert np.allclose(torch["pos_runtime"], [-14.649, 187.725, 37.066], atol=1e-3) and torch["fade"] == [0.5, 3.5]
    blob = (tmp_path / LC.LIGHTING_FILE).read_bytes()
    LC.read_file(blob)
    assert rep["file"]["bytes"] == len(blob)


def test_source_tone_uses_distinct_msb_binding_and_preserves_payloads():
    from types import SimpleNamespace as N
    msb = N(collisions=[N(name="h0000B1", ambient_light_id=33, fog_id=20,
                         point_light_id=20, tone_map_id=77, tone_correction_id=10)], lights=[])
    zones, _ = LC.load_msb_lighting(msb)
    assert zones[0].tonemap_id == 77 and zones[0].tonecorrect_id == 10
    src = _source()
    src.tonecorrects[10] = (1.06, 1.06, 1.06, 1.15, 1.13, 1.14, .83, 0, 1)
    converted = LC.convert("m10_01_00_00", src, zones, [], _envs())
    direct = LC.build_file(converted)
    converted.tones = []
    old = LC.build_file(converted)
    new = LC.add_source_tones(old, src, zones)
    assert new == direct
    before = F.read_container(old, LC.LIGHTING_MAGIC, 1)
    after = F.read_container(new, LC.LIGHTING_MAGIC, 1)
    for tag in before.sections:
        assert before.section(tag) == after.section(tag)
    tone = LC.read_file(new)["tones"][0]
    assert tone[1] == 10 and np.allclose(tone[2:], src.tonecorrects[10])
    assert LC.add_source_tones(new, src, zones) == new
    with pytest.raises(LC.LightingError, match="do not match"):
        LC.add_source_tones(new, src, [])
    with pytest.raises(LC.LightingError, match="missing"):
        LC.tone_bindings(LC.SourceLighting(), zones)
    src.tonecorrects[10] = (float("nan"),)*9
    with pytest.raises(LC.LightingError, match="invalid"):
        LC.tone_bindings(src, zones)


def test_only_anor_londo_has_a_second_look(game_dir):
    """2003[19] sets the drawing parameters of a map area: two shorts, the area and the slot (native 0x566420). Slot 1 is
    asked for by one map's script; it is a dim light and a blue haze where slot 0 is gold."""
    from dsconv import emevd
    asked = {}
    for path in sorted((game_dir / "event").glob("m*.emevd.dcx")):
        for event in emevd.load(path).values():
            for i in event.instructions:
                if i.kind == (2003, 19):
                    area, slot = struct.unpack("<hh", i.args)
                    if path.name.startswith(f"m{area}_") and slot == 1:
                        asked[path.name.split(".")[0]] = slot
    assert asked == LC.SECOND_LOOKS
    path = LC.draw_param_path(game_dir, "m15_01_00_00")
    day, night = LC.load_draw_params(path), LC.load_draw_params(path, 1)
    assert day.lights.keys() == night.lights.keys() and day.fogs.keys() == night.fogs.keys()
    assert day.fogs[10].rgb[0] > day.fogs[10].rgb[2] and night.fogs[10].rgb[0] < night.fogs[10].rgb[2]
