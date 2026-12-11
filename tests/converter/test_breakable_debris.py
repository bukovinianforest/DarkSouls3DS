"""Debris models of the breakable props: piece tables, the bind-pose clip, the pack layout."""
import os
import struct
from pathlib import Path

import pytest

from conftest import ROOT
from dsconv import breakable_debris as D, formats as F

TEX3DS = Path(os.environ.get("TEX3DS", os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "tools/bin/tex3ds")))
MAPS = ("m10_01_00_00", "m10_02_00_00", "m18_01_00_00")
_cache = {}


@pytest.fixture(scope="module")
def game(game_dir):
    if not TEX3DS.exists():
        pytest.skip("tex3ds not available (set TEX3DS)")
    return game_dir


@pytest.fixture(scope="module")
def converter(tmp_path_factory):
    from dsconv import textures as T
    return T.Tex3dsConverter(TEX3DS, tmp_path_factory.mktemp("texcache"), 2)


def export(game, converter, tmp_path_factory, model, map_id="m10_01_00_00"):
    key = (model, map_id)
    if key not in _cache:
        out = tmp_path_factory.mktemp(model)
        unmatched = {}
        _cache[key] = (out, D.export_debris(game / "obj", model, out, tex_conv=converter, unmatched=unmatched,
                                            texture_source=D.map_texture_source(game, map_id)))
        _cache[key + ("unmatched",)] = unmatched
    return _cache[key]


def test_barrel_pieces(game, converter, tmp_path_factory):
    _, (_, _, pieces) = export(game, converter, tmp_path_factory, "o1150")
    assert len(pieces) == 22 and sum(p.fixed for p in pieces) == 0
    assert all(p.mass > 0 and p.radius > 0 for p in pieces)


def test_church_urn_fixed_base(game, converter, tmp_path_factory):
    _, (_, _, pieces) = export(game, converter, tmp_path_factory, "o8410", "m18_01_00_00")
    assert len(pieces) == 31 and sum(p.fixed for p in pieces) == 1
    assert [p.mass for p in pieces if p.fixed] == [0.0]


def test_dsa_valid_with_bind_pose_clip(game, converter, tmp_path_factory):
    from dsconv.validate import validate_character_bytes
    out, (dsa, textures, pieces) = export(game, converter, tmp_path_factory, "o1150")
    result = validate_character_bytes(dsa, out)
    assert result["errors"] == []
    c = F.read_character(dsa)
    assert len(c.section("ANIM", F.CHAR_ANIM)) == 1
    bones = c.section("BONE", F.CHAR_BONE)
    info = c.section("INFO", F.CHAR_INFO)[0]
    assert info[2] == len(bones) and [b[1] for b in bones] == list(range(len(bones)))   # one track per bone
    assert len(c.section("KEYS", F.ANIM_KEY)) == len(bones)                              # one key per bone
    assert textures and all(t for t in textures)
    assert D.dsa_bone_names(dsa)[pieces[0].bone].startswith("o1150")


def test_largest_set_fits_pool_and_unmatched_are_listed(game, converter, tmp_path_factory):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv import breakables as B
    from dsconv.gameparam import scan_gameparam
    params = scan_gameparam(game)[0]["ObjectParam"].rows
    counts, orphans = {}, {}
    for name in MAPS:
        msb = MSB.from_path(game / f"map/MapStudio/{name}.msb")
        entries = B.breakable_table(msb, params, B.MAP_IDS[name], obj_dir=game / "obj")
        for number in D.breakable_models(entries):
            model = f"o{number:04d}"
            try:
                _out, (_dsa, _tex, pieces) = export(game, converter, tmp_path_factory, model, name)
            except ValueError as ex:
                assert "no broken variant" in str(ex), (model, ex)
                continue
            counts[model] = len(pieces)
            bodies = _cache[(model, name) + ("unmatched",)]["bodies_without_bone"]
            if bodies:
                orphans[model] = bodies
    assert counts and max(counts.values()) <= D.MAX_PIECES_PER_MODEL
    assert max(counts.values()) == 84
    # bodies without a bone are listed, never emitted: o1000 / o1001 body "_23" and o1122 body "o1122_53"
    assert orphans == {"o1000": ["_23"], "o1001": ["_23"], "o1122": ["o1122_53"]}


def test_unmatched_body_without_collector_raises(game, converter, tmp_path_factory):
    with pytest.raises(D.DebrisError, match="without a bone"):
        D.export_debris(game / "obj", "o1000", tmp_path_factory.mktemp("o1000"), tex_conv=converter,
                        texture_source=D.map_texture_source(game, "m10_01_00_00"))


def test_missing_broken_variant_is_refused(game):
    from dsconv import animated_objects as AO
    # o8520 (the Asylum wall) has an intact model only in some objbnds; pick any object without "_1"
    from soulstruct.containers import Binder
    for path in sorted((game / "obj").glob("o*.objbnd.dcx")):
        names = [e.name.lower() for e in Binder.from_path(path).entries]
        model = path.name.split(".")[0]
        if not any(n.endswith(f"{model}_1.flver") for n in names):
            with pytest.raises(ValueError, match="no broken variant"):
                AO.load_debris_binders(game / "obj", model)
            return
    pytest.skip("every object has a broken variant")


def test_unmatched_bodies_are_reported_not_dropped(game, converter, tmp_path_factory):
    from dsconv import animated_objects as AO
    out, (dsa, _t, _p) = export(game, converter, tmp_path_factory, "o1150")
    b = AO.load_debris_binders(game / "obj", "o1150")
    full = D.match_pieces(dsa, b.broken_hkx)
    assert full.bodies_without_bone == [] and len(full.pieces) == 22
    names = D.dsa_bone_names(dsa)
    renamed = names[:1] + ["zz_missing"] + names[2:]
    m = D.match_names(renamed, D.body_pieces(b.broken_hkx))
    assert m.bodies_without_bone == [names[1]] and m.bones_without_body == ["zz_missing"] and len(m.pieces) == 21


def test_pack_layout():
    pieces = [D.Piece(0, 0, (0.0, 0.0, 0.0), 1.0, 2.0)] * 3
    a = (1150, b"A" * 1000, [b"t" * 33, b"u" * 16], pieces)
    b = (8410, b"B" * 17, [], pieces[:1])
    pack, rows = D.write_pack([a, b])
    assert rows == [(1150, 3, 0, 0, len(pack) - rows[1][4], 2), (8410, 1, 3, rows[1][3], rows[1][4], 0)]
    assert all(r[3] % 16 == 0 and r[4] % 16 == 0 for r in rows) and rows[0][3] + rows[0][4] == rows[1][3]
    assert rows[1][3] + rows[1][4] == len(pack)
    dsa, tex = D.split_block(pack[rows[0][3]:rows[0][3] + rows[0][4]], 2)
    assert dsa == a[1] and tex == a[2]
    assert struct.unpack_from("<3I", pack) == (1000, 33, 16)
    dsa, tex = D.split_block(pack[rows[1][3]:], 0)
    assert dsa == b[1] and tex == []
    F.pack_breakables(1001, 0, 0, [], [], rows, D.piece_rows(pieces + pieces[:1]))     # the sidecar accepts the rows


def test_static_remnants_are_counted(game, converter, tmp_path_factory):
    """Visible triangles on bodiless bones stay at the bind pose (static stumps/bases); no piece is emitted for them."""
    expected = {"o1230": (136, 393, [0]), "o1231": (127, 889, [0]), "o1233": (86, 194, [0]), "o1240": (80, 328, [0, 14])}
    for model, (static, total, bones) in expected.items():
        export(game, converter, tmp_path_factory, model)
        report = _cache[(model, "m10_01_00_00", "unmatched")]["static"]
        assert (report["static_triangles"], report["triangles"], report["static_bones"]) == (static, total, bones), model
    for model in ("o1122", "o1133", "o1176"):               # their bodiless bones carry no visible triangle
        export(game, converter, tmp_path_factory, model)
        assert _cache[(model, "m10_01_00_00", "unmatched")]["static"]["static_triangles"] == 0


def test_debris_meshes_are_simplified_on_the_debris_path_only(game, converter, tmp_path_factory):
    _, (dsa, _t, pieces) = export(game, converter, tmp_path_factory, "o1150")
    full = D.export_debris(game / "obj", "o1150", tmp_path_factory.mktemp("full"), tex_conv=converter,
                           texture_source=D.map_texture_source(game, "m10_01_00_00"), simplify=False)
    tris = lambda d: D.static_report(d, [])["triangles"]
    assert tris(dsa) < tris(full[0]) and len(pieces) == len(full[2]) == 22
    assert D.dsa_bone_names(dsa) == D.dsa_bone_names(full[0])
    assert [p.bone for p in pieces] == [p.bone for p in full[2]]
