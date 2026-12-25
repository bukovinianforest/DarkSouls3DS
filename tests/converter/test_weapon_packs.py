"""Weapon class packs (wp_aNN.dsa): clip set, display bits, skeleton identity with c0000.

Synthetic tests run everywhere. The real-data tests build packs from the installed game
(DS_SOURCE_ROOT), tex3ds and a converted c0000.dsa (WEAPON_PACK_BASE_DSA);
they skip when any of these is absent.
"""
import json
import os
from pathlib import Path

import numpy as np
import pytest

from dsa_fixture import fixture_dsa
from dsconv import formats as F
from dsconv.gameplay import weapon_class_source as S

ROOT = Path(__file__).resolve().parents[2]
BASE_DSA = Path(os.environ["WEAPON_PACK_BASE_DSA"]) if os.environ.get("WEAPON_PACK_BASE_DSA") else None


def _anim_ids(data):
    return [a[0] for a in F.read_character(data).section("ANIM", F.CHAR_ANIM)]


def _header_rows(path, array):
    from dsconv import weapon_packs as WP
    return WP._table_rows((ROOT / path).read_text(), array)


# --- synthetic -----------------------------------------------------------------------------------

def test_pack_clip_ids_sorted_unique_and_cover_source_clips():
    from dsconv import weapon_packs as WP
    for pack, weapons in WP.packs().items():
        ids = WP.pack_clip_ids(pack)
        if pack in WP.SHIELD_GROUPS:
            # Mesh only (test_shield_pack_is_mesh_only), plus the greatshields' own guard clips.
            assert ids == sorted(WP.SHIELD_PACK_CLIPS.get(pack, ()))
            continue
        assert ids == sorted(set(ids))
        for weapon in weapons:
            for logical in S.weapon_pack_clips(S.WEAPONS[weapon].motion):
                source = S.source_clip(weapon, logical)
                if source is None:
                    continue
                # Common clips (a00..a1x) stay in c0000: the pack never duplicates them.
                assert (source in ids) == (source // 10000 >= WP.BASE_GROUP_LIMIT), (weapon, logical)
                resolved = S.resolve_import(source)
                assert (resolved in ids) == (resolved // 10000 >= WP.BASE_GROUP_LIMIT)
        assert all(clip // 10000 >= WP.BASE_GROUP_LIMIT for clip in ids)
    # Every weapon of the classes is in exactly one pack, but the ones without a mesh or skeleton of their own.
    placed = [w for weapons in WP.packs().values() for w in weapons]
    assert len(placed) == len(set(placed))
    assert set(placed) == {w for g in S.ENABLED_GROUPS for w in S.class_weapons(g)}


def test_pack_clip_ids_examples():
    from dsconv import weapon_packs as WP
    ids = set(WP.pack_clip_ids(30))
    assert {303100, 333100, 305000, 305002, 305003} <= ids   # a30_3100 <- a33_3100 kept under both ids
    assert S.source_clip(700000, 3300) in ids                  # Hand Axe heavy from its special group
    a23 = set(WP.pack_clip_ids(23))
    assert {233000, 533300, 584300, 234900, 235000, 235050} <= a23
    assert 110 not in a23   # a23_5100 fully imports a00_0110, a base clip


def test_pack_covers_existing_generated_rows():
    from dsconv import weapon_packs as WP
    weapons = set(S.CLASS_GROUPS[23]) & set(WP.pack_weapons(23))
    ids = set(WP.pack_clip_ids(23))
    rows = {e["id"]: e for e in json.loads((ROOT / WP.EQUIPMENT_DATA).read_text())["equipment"]}
    assert weapons <= set(rows)
    assert WP.generated_table_clips(weapons) <= ids
    for array in ("kMotions", "kRiposteMotions"):
        rows = [row for row in _header_rows("src/gameplay/combat/critical_source_tables.h", array)
                if row[0] in weapons]
        assert rows and {row[1] for row in rows} <= ids
    # Every enabled class: every generated row of its weapons finds its clip in the pack.
    # The mesh-only shield pack holds no clip: the shields' generated clips (parry) stay in c0000.
    from dsconv.player import is_pack_clip
    for pack, held in WP.packs().items():
        clips = WP.generated_table_clips(held)
        if pack in WP.SHIELD_GROUPS:
            assert not any(is_pack_clip(c) for c in clips)
        else:
            assert {c for c in clips if c // 10000 >= WP.BASE_GROUP_LIMIT} <= set(WP.pack_clip_ids(pack)), pack


def test_pack_bits_unique():
    from dsconv import weapon_packs as WP
    from dsconv.player import PLAYER_EQUIPMENT
    baked = {wid for wid, _, _ in PLAYER_EQUIPMENT}
    for pack in WP.packs():
        bits = WP.pack_part_bits(pack)
        assert list(bits) == sorted(w for w in WP.pack_weapons(pack) if w not in baked and not S.rig_model(w))
        assert all(0 <= b < 64 and b != 31 for b in bits.values())
        # Two weapons share a bit exactly when they have the same model.
        models = {w: S.WEAPONS[w].model for w in bits}
        assert len(set(bits.values())) == len(set(models.values())), pack
        assert all((bits[a] == bits[b]) == (models[a] == models[b]) for a in bits for b in bits), pack
    assert WP.pack_part_bits(20)[100000] == 0
    assert WP.pack_part_bits(30) == {700000: 0, 701000: 1, 705000: 2}
    assert WP.pack_part_bits(71) == {101000: 0}


def test_shield_pack_is_mesh_only():
    """wp_a48 holds the meshes of the shields not baked into c0000 and no clip: shield clips stay in
    c0000 (guard, parry and the a91 Buckler parry are base clips)."""
    from dsconv import weapon_packs as WP
    from dsconv.player import PLAYER_EQUIPMENT
    baked = {wid for wid, _, _ in PLAYER_EQUIPMENT}
    assert WP.pack_clip_ids(WP.SHIELD_GROUP) == []
    bits = WP.pack_part_bits(WP.SHIELD_GROUP)
    assert {1405000, 1460000} <= set(bits) and not set(bits) & baked


def test_pack_info_and_bones_match_base():
    from dsconv import weapon_packs as WP
    base = fixture_dsa()
    c = F.read_character(base)
    info = list(c.section("INFO", F.CHAR_INFO)[0])

    def variant(info_row=None, bones=None):
        w = F.ContainerWriter(F.CHAR_MAGIC, c.version)
        for tag in c.sections:
            payload, count = c.section(tag)
            if tag == "INFO" and info_row is not None:
                payload = F.CHAR_INFO.pack(*info_row)
            if tag == "BONE" and bones is not None:
                payload = bones
            w.add_section(tag, payload, count)
        return w.build()

    # Per-file mesh fields (name, bounds, dequantisation, radius, vertex bytes) may differ.
    mesh = list(info)
    mesh[0] = b"wp_a23"
    mesh[3:9] = [0.0] * 6
    mesh[9:15] = [1e-5, 1e-5, 1e-5, 0.0, 0.0, 0.0]
    mesh[15], mesh[16] = 0.5, 0
    WP.check_pack_skeleton(variant(mesh), base)
    WP.check_pack_skeleton(base, base)
    tracks = list(info)
    tracks[2] = 1
    with pytest.raises(ValueError, match="INFO"):
        WP.check_pack_skeleton(variant(tracks), base)
    bones = bytearray(c.section("BONE")[0])
    bones[-1] ^= 1
    with pytest.raises(ValueError, match="BONE"):
        WP.check_pack_skeleton(variant(bones=bytes(bones)), base)


def test_table_rows_parse_only_the_named_array():
    from dsconv import weapon_packs as WP
    text = "x A[]={\n {1,2},\n {3,4},\n};\nconstexpr B[] = {\n    {5,6.0f,false},\n};\n"
    assert WP._table_rows(text, "A") == [(1, 2), (3, 4)]
    assert WP._table_rows(text, "B") == [(5, None, None)]
    with pytest.raises(ValueError):
        WP._table_rows(text, "C")


def _clip_pack(clips, tracks=1):
    """A DSA with only the clip sections: clips = [(id, frames, keys, events, root samples)]."""
    anims, keys, events, rmix, rmot = [], b"", b"", [], b""
    for ident, frames, k, e, r in clips:
        anims.append(F.CHAR_ANIM.pack(ident, frames, 0, 30.0, frames / 30, 1e-3, len(keys), len(events) // F.TAE_EVENT.size,
                                      len(e) // F.TAE_EVENT.size, b"clip"))
        rmix.append(F.CHAR_ROOT_MOTION.pack(len(rmot) // F.ROOT_MOTION_SAMPLE.size, len(r) // F.ROOT_MOTION_SAMPLE.size))
        keys, events, rmot = keys + k, events + e, rmot + r
    w = F.ContainerWriter(F.CHAR_MAGIC, F.CHAR_VERSION)
    w.add_section("INFO", F.CHAR_INFO.pack(b"wp", 1, tracks, *[0.0] * 12, 1.0, 0, 0, 0, 0, 0), 1)
    w.add_section("ANIM", b"".join(anims), len(anims))
    w.add_section("KEYS", keys, len(keys) // F.ANIM_KEY.size)
    w.add_section("EVNT", events, len(events) // F.TAE_EVENT.size)
    w.add_section("RMIX", b"".join(rmix), len(rmix))
    w.add_section("RMOT", rmot, len(rmot) // F.ROOT_MOTION_SAMPLE.size)
    return w.build()


def test_shared_clip_conflicts_synthetic():
    """A clip id stored in two packs must be stored identically; a clip's offsets and name may differ."""
    from dsconv import weapon_packs as WP
    key = lambda v: F.ANIM_KEY.pack(0, 0, 0, 32767, v, 0, 0, 0)
    event = F.TAE_EVENT.pack(1, 0.1, 0.2, 0, 0, b"")
    root = F.ROOT_MOTION_SAMPLE.pack(0.0, 0.0, 0.5, 0.0)
    shared = (233400, 2, key(1) + key(2), event, root)
    a23 = _clip_pack([(233000, 1, key(9), b"", b""), shared])
    a28 = _clip_pack([shared, (283000, 1, key(7), event, b"")])
    assert WP.shared_clip_conflicts({23: a23, 28: a28}) == (1, [])
    for changed, what in (((233400, 2, key(1) + key(3), event, root), "keys"),
                          ((233400, 2, key(1) + key(2), b"", root), "header, events"),
                          ((233400, 2, key(1) + key(2), event, b""), "root motion")):
        other = _clip_pack([changed])
        assert WP.shared_clip_conflicts({23: a23, 27: other}) == (
            1, [f"clip 233400: wp_a27.dsa differs from wp_a23.dsa ({what})"])
    assert WP.shared_clip_conflicts({23: a23, 27: _clip_pack([shared], tracks=2)})[1][0].endswith("(track count)")


# Converted packs (the all-classes bundle of the weapon-classes work, or WEAPON_PACK_BUNDLE).
BUNDLE = Path(os.environ.get("WEAPON_PACK_BUNDLE",
                             ROOT / "out/weapon-classes-20261214/task11/c27/bundle/DarkSouls3DS"))


def test_real_bundle_shared_clips_identical():
    """Every clip id stored in more than one wp_aNN.dsa of a converted map is stored identically
    (CompositeCharacter::build refuses the view otherwise)."""
    from dsconv import weapon_packs as WP
    # One folder for every map since the generic maps; each map had its own before.
    folders = sorted({p.parent for where in ("chars", "maps/*/chars") for p in BUNDLE.glob(f"{where}/c0000/wp_a*.dsa")})
    if not folders:
        pytest.skip(f"no converted weapon packs under {BUNDLE} (set WEAPON_PACK_BUNDLE)")
    total = 0
    for folder in folders:
        packs = {int(p.stem[4:]): p.read_bytes() for p in folder.glob("wp_a*.dsa")}
        shared, errors = WP.shared_clip_conflicts(packs)
        assert errors == [], folder
        total += shared
    assert total > 0   # a23/a27/a28 share 233400/233201: the check compared something


# --- real data -----------------------------------------------------------------------------------

@pytest.fixture(scope="module")
def real(game_dir, tmp_path_factory):
    import convert as CONV
    from dsconv import gameparam as GP
    from dsconv import textures as T
    from dsconv.profiles import PROFILES
    tex3ds = CONV.find_tex3ds()
    if tex3ds is None:
        pytest.skip("tex3ds not available")
    if BASE_DSA is None or not BASE_DSA.exists():
        pytest.skip("converted c0000.dsa not available")
    from dsconv import weapon_packs as WP
    out = tmp_path_factory.mktemp("packs")
    conv = T.Tex3dsConverter(tex3ds, out / "cache", 4)
    tables, _ = GP.scan_gameparam(game_dir)
    packs = {group: WP.convert_weapon_pack(game_dir, tables, group, out / "c0000", conv, PROFILES["low"],
                                           base_dsa=BASE_DSA)
             for group in (23, 30, 48)}
    return dict(out=out, conv=conv, packs=packs, game_dir=game_dir, tables=tables)


@pytest.mark.parametrize("group", (23, 30, 48))
def test_real_pack_valid_and_matches_base(real, group):
    from dsconv import weapon_packs as WP
    from dsconv.validate import validate_character_bytes
    path = real["packs"][group]
    assert path == real["out"] / "c0000" / f"wp_a{group:02d}.dsa"
    data = path.read_bytes()
    assert validate_character_bytes(data, path.parent)["errors"] == []
    WP.check_pack_skeleton(data, BASE_DSA.read_bytes())
    assert F.read_character(data).section("BONE")[0] == F.read_character(BASE_DSA.read_bytes()).section("BONE")[0]
    assert _anim_ids(data) == WP.pack_clip_ids(group)


def test_real_pack_draws_only_the_weapons_not_baked(real):
    from dsconv import weapon_packs as WP
    c = F.read_character(real["packs"][23].read_bytes())
    shown = {m[7] for m in c.section("MATL", F.MATERIAL)}
    assert shown == {b + 1 for b in WP.pack_part_bits(23).values()}
    assert c.version == F.CHAR_VERSION


def test_real_pack_hit_volumes_and_bits(real):
    from dsconv import weapon_packs as WP
    c = F.read_character(real["packs"][30].read_bytes())
    bones = [b[-1].split(b"\0")[0].decode() for b in c.section("BONE", F.CHAR_BONE)]
    volumes = c.section("HITV", F.CHAR_HIT_VOLUME)
    names = sorted(v[-1].split(b"\0")[0].decode() for v in volumes)
    models = sorted(f"WP_A_{S.WEAPONS[w].model:04d}" for w in WP.pack_part_bits(30))
    assert names == models
    assert {bones[v[0]] for v in volumes} == {"R_Weapon"}
    selectors = {m[7] for m in c.section("MATL", F.MATERIAL)}
    assert selectors == {bit + 1 for bit in WP.pack_part_bits(30).values()}
    assert c.version == F.CHAR_VERSION   # every bit < 32


def test_enabling_the_shield_pack_keeps_shield_clips_in_c0000():
    """With a48 enabled, c0000 still holds every a48/a91 clip (guard, parry, Buckler parry): the mesh-only
    pack adds no clip group to the stripped set."""
    from dsconv import player as P
    base = P.pack_clip_groups(S.ENABLED_GROUPS)
    assert P.pack_clip_groups(S.ENABLED_GROUPS + (48,)) == base
    assert not {48, 91} & base and base == P.PACK_GROUPS


def test_real_shield_pack_meshes_without_clips(real):
    from dsconv import weapon_packs as WP
    c = F.read_character(real["packs"][48].read_bytes())
    assert _anim_ids(real["packs"][48].read_bytes()) == []
    bits = WP.pack_part_bits(48)
    assert {m[7] for m in c.section("MATL", F.MATERIAL)} == {bit + 1 for bit in bits.values()}
    bones = [b[-1].split(b"\0")[0].decode() for b in c.section("BONE", F.CHAR_BONE)]
    assert {bones[b[7]] for b in c.section("SBAT", F.SKIN_BATCH)} == {"L_Weapon"}


def test_imported_clip_keys_equal_source(real):
    """a30_3100 fully imports a33_3100: its keys are a33_3100's, converted on their own."""
    from dsconv import character as CH
    from dsconv import weapon_packs as WP
    from dsconv.player import load_player_binders
    from dsconv.profiles import PROFILES
    assert S.FULL_IMPORTS[303100] == 333100
    pack = F.read_character(real["packs"][30].read_bytes())
    game = real["game_dir"]
    binders = load_player_binders(game / "chr", game / "parts", [], [])
    binders.parts = []
    binders.geometry_optional = True
    binders.animation_sources, binders.event_sources = WP.clip_sources(binders.anibnd.entries, (333100,))
    out = real["out"] / "direct"
    CH.convert_character(None, "direct", [], out, real["conv"], PROFILES["low"], (333100,), binders=binders,
                         hidden_parts=set())
    direct = F.read_character((out / "direct.dsa").read_bytes())

    def keys(c, clip):
        tracks = c.section("INFO", F.CHAR_INFO)[0][2]
        row = next(a for a in c.section("ANIM", F.CHAR_ANIM) if a[0] == clip)
        size = row[1] * tracks * F.ANIM_KEY.size
        return row[1:6], c.section("KEYS")[0][row[6]:row[6] + size]

    assert keys(pack, 303100) == keys(direct, 333100)
    assert np.frombuffer(keys(pack, 303100)[1], np.uint8).size > 0
