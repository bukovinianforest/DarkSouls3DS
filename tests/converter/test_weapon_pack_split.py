"""Weapon-class split of the player file (stage 1, Task 3): c0000.dsa keeps the common clips, every clip of
an enabled class's pack groups lives in chars/c0000/wp_aNN.dsa next to each in-map c0000*.dsa variant.

Synthetic tests run everywhere. The real-data test builds the enabled packs from the installed game
(DS_SOURCE_ROOT), tex3ds and a golden c0000.dsa (WEAPON_PACK_GOLDEN_DSA); it skips when
any of these is absent.
"""
import os
from pathlib import Path

import pytest

from dsa_fixture import fixture_dsa
from dsconv import formats as F
from dsconv import player as PL
from dsconv.gameplay import weapon_class_source as S

GOLDEN_DSA = Path(os.environ["WEAPON_PACK_GOLDEN_DSA"]) if os.environ.get("WEAPON_PACK_GOLDEN_DSA") else None
TRACKS = 2


def _pack_groups():
    # The shield pack (a48) is mesh only: the shield groups a48/a91 keep their clips in c0000.
    return {g for e in S.packs() if e not in S.SHIELD_GROUPS for g in S.pack_groups(e)}


def _ids(data):
    return [a[0] for a in F.read_character(data).section("ANIM", F.CHAR_ANIM)]


def clip_dsa(clips, *, shared=(), hitv=False, vdat_byte=None, dummies=None):
    """fixture_dsa with TRACKS animation tracks and `clips` = [(id, frames, events)]; each clip gets its own
    keys (translation x = id % 30000 + frame), `events` TAE rows and root motion (one sample per frame, two
    or more frames). `shared` = [(alias, source)]: the alias reuses the source's key and root-motion
    ranges with its own events (as append_hkx_alias writes)."""
    base = F.read_character(fixture_dsa())
    keys, events, anims, motion, roots, by_id = bytearray(), bytearray(), [], bytearray(), [], {}
    for ident, frames, nevents in clips:
        koff = len(keys)
        for f in range(frames):
            for t in range(TRACKS):
                keys.extend(F.ANIM_KEY.pack(0, 0, 0, 32767, ident % 30000 + f, t, 0, 0))
        first = len(events) // F.TAE_EVENT.size
        for e in range(nevents):
            events.extend(F.TAE_EVENT.pack(ident % 1000 + e, 0.1 * e, 0.1 * e + 0.05, 0, 0, b"p" * 16))
        count = frames if frames > 1 else 0
        root = (len(motion) // F.ROOT_MOTION_SAMPLE.size, count)
        for f in range(count):
            motion.extend(F.ROOT_MOTION_SAMPLE.pack(float(ident % 1000), 0.0, float(f), 0.0))
        row = (ident, frames, 0, 30.0, frames / 30.0, 1.0, koff, first, nevents, b"clip")
        anims.append(row)
        roots.append(root)
        by_id[ident] = (row, root)
    for alias, source in shared:
        row, root = by_id[source]
        first = len(events) // F.TAE_EVENT.size
        events.extend(F.TAE_EVENT.pack(77, 0.0, 0.1, 0, 0, b"a" * 16))
        anims.append((alias,) + row[1:7] + (first, 1, b"alias"))
        roots.append(root)
    info = list(base.section("INFO", F.CHAR_INFO)[0])
    info[2] = TRACKS
    replace = {
        "INFO": (F.CHAR_INFO.pack(*info), 1),
        "ANIM": (b"".join(F.CHAR_ANIM.pack(*a) for a in anims), len(anims)),
        "KEYS": (bytes(keys), len(keys) // F.ANIM_KEY.size),
        "EVNT": (bytes(events), len(events) // F.TAE_EVENT.size),
    }
    if vdat_byte is not None:
        vdat = bytearray(base.section("VDAT")[0])
        vdat[0] = vdat_byte
        replace["VDAT"] = (bytes(vdat), 1)
    w = F.ContainerWriter(F.CHAR_MAGIC, base.version)
    for tag in base.sections:
        w.add_section(tag, *replace.get(tag, base.section(tag)))
    w.add_section("RMIX", b"".join(F.CHAR_ROOT_MOTION.pack(*r) for r in roots), len(roots))
    w.add_section("RMOT", bytes(motion), len(motion) // F.ROOT_MOTION_SAMPLE.size)
    if hitv:
        w.add_section("HITV", b"", 0)
    if dummies is not None:
        w.add_section("DMY1", b"".join(F.CHAR_DUMMY.pack(*d) for d in dummies), len(dummies))
    return w.build()


def clip_bytes(data, ident):
    """(ANIM fields without offsets, KEYS bytes, EVNT bytes, root-motion samples) of one clip."""
    c = F.read_character(data)
    anims = c.section("ANIM", F.CHAR_ANIM)
    i = [a[0] for a in anims].index(ident)
    a = anims[i]
    size = a[1] * c.section("INFO", F.CHAR_INFO)[0][2] * F.ANIM_KEY.size
    keys = c.section("KEYS")[0][a[6]:a[6] + size]
    events = c.section("EVNT")[0][a[7] * F.TAE_EVENT.size:(a[7] + a[8]) * F.TAE_EVENT.size]
    samples = b""
    if "RMIX" in c.sections:
        first, count = c.section("RMIX", F.CHAR_ROOT_MOTION)[i]
        samples = c.section("RMOT")[0][first * F.ROOT_MOTION_SAMPLE.size:(first + count) * F.ROOT_MOTION_SAMPLE.size]
    return a[:6] + a[8:], keys, events, samples


# --- synthetic -----------------------------------------------------------------------------------

def test_c0000_has_no_class_clips():
    groups = _pack_groups()
    assert {20, 23, 28, 53, 58} <= groups
    assert PL.PACK_GROUPS == frozenset(groups)
    assert not [c for c in PL.PLAYER_ANIMS if c // 10000 in groups]
    assert PL.PLAYER_COMMON_ANIMS == PL.PLAYER_ANIMS
    # Nothing is lost: the moved clips are exactly the old list's pack-group clips, each in a pack.
    from dsconv import weapon_packs as WP
    in_packs = {c for e in WP.packs() for c in WP.pack_clip_ids(e)}
    assert PL.PLAYER_PACK_ANIMS and set(PL.PLAYER_PACK_ANIMS) <= in_packs
    assert all(c // 10000 in groups for c in PL.PLAYER_PACK_ANIMS)
    assert not set(PL.PLAYER_PACK_ANIMS) & set(PL.PLAYER_COMMON_ANIMS)
    # Common clips the hands and other systems use stay: guard, parry, Target Shield. The bow's went to its pack.
    assert {0, 1, 100, 485100, 915100} <= set(PL.PLAYER_ANIMS) and 445500 not in PL.PLAYER_ANIMS
    assert PL.is_pack_clip(233000) and PL.is_pack_clip(584300) and PL.is_pack_clip(723300)
    assert not PL.is_pack_clip(485100) and not PL.is_pack_clip(915100) and not PL.is_pack_clip(7540)


def test_remove_animations_keeps_other_clips_byte_identical():
    from dsconv.animation_patch import remove_animations
    from dsconv.validate import validate_character_bytes
    data = clip_dsa([(0, 3, 2), (233000, 4, 3), (500, 1, 0), (584300, 2, 1), (7, 5, 1)], shared=((9, 233000),))
    assert validate_character_bytes(data)["errors"] == []
    out = remove_animations(data, (233000, 584300))
    assert validate_character_bytes(out)["errors"] == []
    assert _ids(out) == [0, 500, 7, 9]
    for ident in (0, 500, 7, 9):
        assert clip_bytes(out, ident) == clip_bytes(data, ident)
    a = F.read_character(data)
    b = F.read_character(out)
    for tag in a.sections:
        if tag not in ("ANIM", "KEYS", "EVNT", "RMIX", "RMOT"):
            assert b.section(tag) == a.section(tag)
    assert list(b.sections) == list(a.sections)
    # The alias keeps sharing its source's key range (one copy, as the runtime's key owner expects).
    assert len(b.section("KEYS")[0]) == (3 + 1 + 5 + 4) * TRACKS * F.ANIM_KEY.size
    assert remove_animations(data, ()) == data
    with pytest.raises(ValueError, match="absent"):
        remove_animations(data, (123,))


def test_strip_pack_clips():
    from dsconv import weapon_packs as WP
    data = clip_dsa([(0, 2, 1), (203000, 2, 1), (533300, 3, 1), (485100, 2, 1), (915100, 2, 0)])
    out = WP.strip_pack_clips(data)
    assert _ids(out) == [0, 485100, 915100]
    assert WP.strip_pack_clips(out) == out


def test_extend_player_does_not_keep_or_add_class_clips():
    from dsconv.gameplay.creator_resources import extend_player
    base = clip_dsa([(0, 2, 1), (233000, 3, 2), (584300, 2, 1), (7540, 2, 1)], hitv=True)
    assembly = clip_dsa([(0, 2, 1)], hitv=True, vdat_byte=7)
    motion = clip_dsa([(0, 2, 1), (203000, 2, 1), (283000, 2, 1), (915100, 3, 1)], hitv=True)
    out = extend_player(base, assembly, motion)
    assert _ids(out) == [0, 7540, 915100]
    assert F.read_character(out).section("VDAT") == F.read_character(assembly).section("VDAT")
    for ident in (0, 7540):
        assert clip_bytes(out, ident) == clip_bytes(base, ident)
    assert clip_bytes(out, 915100) == clip_bytes(motion, 915100)


def test_drake_sword_merge_adds_no_pack_clip():
    """The Drake Sword step adds its geometry and dummy 1, never a58_4300 (the a23 pack holds it), and drops
    the pack clips a fat base still holds; the creator step after it keeps c0000 free of them."""
    from dsconv.gameplay import drake_sword_assembly as DS
    from dsconv.gameplay.creator_resources import extend_player
    base = clip_dsa([(0, 2, 1), (233000, 3, 2), (533300, 2, 1), (7540, 2, 1)], hitv=True,
                    dummies=[(2, 1, 0.0, 0.0, 0.0), (230, 0, 0.0, 1.0, 0.0)])
    fresh = clip_dsa([], hitv=True, vdat_byte=9, dummies=[(1, 1, 0.0, 0.0, 0.5), (2, 1, 0.0, 0.0, 0.0)])
    merged = DS.merge(base, fresh)
    assert _ids(merged) == [0, 7540]
    m = F.read_character(merged)
    assert m.section("DMY1", F.CHAR_DUMMY) == [(2, 1, 0.0, 0.0, 0.0), (230, 0, 0.0, 1.0, 0.0), (1, 1, 0.0, 0.0, 0.5)]
    assert m.section("VDAT") == F.read_character(fresh).section("VDAT")
    for ident in (0, 7540):
        assert clip_bytes(merged, ident) == clip_bytes(base, ident)
    assert _ids(DS.merge(merged, fresh)) == [0, 7540]          # repeatable: dummy 1 already bound identically
    moved = clip_dsa([], hitv=True, dummies=[(1, 1, 0.0, 0.0, 0.25)])
    with pytest.raises(ValueError, match="dummy"):
        DS.merge(merged, moved)
    # Either order of the drake-sword and creator steps ends without a pack clip.
    motion = clip_dsa([(0, 2, 1), (584300, 2, 1), (915100, 2, 1)], hitv=True)
    for final in (extend_player(merged, fresh, motion), DS.merge(extend_player(base, fresh, motion), fresh)):
        assert _ids(final) == [0, 7540, 915100]


def test_drake_sword_merge_real(game_dir, tmp_path):
    """A fresh Drake Sword conversion (no clips) on the golden c0000: dummy 1 unchanged, pack clips gone."""
    import convert as CONV
    from dsconv import gameparam as GP
    from dsconv import textures as T
    from dsconv.gameplay import drake_sword_assembly as DS
    from dsconv.profiles import PROFILES
    from dsconv.validate import validate_character_bytes
    tex3ds = CONV.find_tex3ds()
    if tex3ds is None:
        pytest.skip("tex3ds not available")
    if GOLDEN_DSA is None or not GOLDEN_DSA.exists():
        pytest.skip("golden c0000.dsa not available")
    tables, _ = GP.scan_gameparam(game_dir)
    out = tmp_path / "drake"
    result = PL.convert_player(game_dir, tables, PL.DEFAULT_PLAYER, out, T.Tex3dsConverter(tex3ds, tmp_path / "cache", 4),
                               PROFILES["low"], anim_ids=(), hair=0)
    assert DS.PART in {r["part"] for r in result.stats["weapons"]}
    golden = GOLDEN_DSA.read_bytes()
    merged = DS.merge(golden, (out / "c0000.dsa").read_bytes())
    assert validate_character_bytes(merged, out)["errors"] == []
    assert _ids(merged) == [c for c in _ids(golden) if not PL.is_pack_clip(c)]
    assert DS.CLIP not in _ids(merged)
    g, m = F.read_character(golden), F.read_character(merged)
    assert m.section("DMY1") == g.section("DMY1")             # golden already had dummy 1: same binding
    for clip in _ids(merged):
        assert clip_bytes(merged, clip) == clip_bytes(golden, clip)


def test_every_appearance_has_packs(tmp_path):
    from dsconv.gameplay.creator_resources import install_packs
    packs = tmp_path / "packs"
    packs.mkdir()
    for group in S.ENABLED_GROUPS:
        (packs / f"wp_a{group:02d}.dsa").write_bytes(b"pack%d" % group)
    (packs / "wp_a_0100.t3x").write_bytes(b"dagger")
    stage = tmp_path / "stage"
    variants = {"m10_01_00_00": ("c0000", "c0000_h1", "c0000_f1000_h0", "c0000_f1000_h1"),
                "m18_01_00_00": ("c0000", "c0000_h1")}
    for m, names in variants.items():
        folder = stage / "maps" / m / "chars" / "c0000"
        folder.mkdir(parents=True)
        for n in names:
            (folder / f"{n}.dsa").write_bytes(b"player")
        install_packs(folder, packs)
        install_packs(folder, packs)   # idempotent
    preview = stage / "ui" / "creator" / "hair0"
    preview.mkdir(parents=True)
    (preview / "c0000.dsa").write_bytes(b"preview")
    expected = {p.name: p.read_bytes() for p in packs.iterdir()}
    folders = {p.parent for p in stage.rglob("c0000*.dsa") if "maps" in p.parts}
    assert len(folders) == 2
    for folder in folders:
        assert {p.name: p.read_bytes() for p in folder.iterdir() if p.name.startswith("wp_a")} == expected
    assert not list(preview.glob("wp_a*"))
    # A pack texture must never replace a different texture of c0000.
    clash = stage / "maps" / "m10_01_00_00" / "chars" / "c0000" / "wp_a_0100.t3x"
    clash.write_bytes(b"other")
    with pytest.raises(ValueError, match="texture"):
        install_packs(clash.parent, packs)


# --- real data -----------------------------------------------------------------------------------

def test_moved_clips_identical(game_dir, tmp_path):
    """Every clip that left c0000 is in a pack with the golden c0000's ANIM fields, EVNT rows, keys and
    root motion; the slimmed golden keeps every other clip byte-identical."""
    import convert as CONV
    from dsconv import gameparam as GP
    from dsconv import textures as T
    from dsconv import weapon_packs as WP
    from dsconv.profiles import PROFILES
    tex3ds = CONV.find_tex3ds()
    if tex3ds is None:
        pytest.skip("tex3ds not available")
    if GOLDEN_DSA is None or not GOLDEN_DSA.exists():
        pytest.skip("golden c0000.dsa not available")
    golden = GOLDEN_DSA.read_bytes()
    tables, _ = GP.scan_gameparam(game_dir)
    conv = T.Tex3dsConverter(tex3ds, tmp_path / "cache", 4)
    paths = WP.convert_enabled_packs(game_dir, tables, tmp_path / "c0000", conv, PROFILES["low"], base_dsa=GOLDEN_DSA)
    assert [p.name for p in paths] == [f"wp_a{g:02d}.dsa" for g in S.packs()]
    packs = {p: p.read_bytes() for p in paths}
    moved = [c for c in _ids(golden) if PL.is_pack_clip(c)]
    assert len(moved) == 83                                 # 79 of the melee classes, 4 of the Short Bow
    for clip in moved:
        holders = [data for data in packs.values() if clip in _ids(data)]
        assert holders, clip
        for data in holders:
            assert clip_bytes(data, clip) == clip_bytes(golden, clip), clip
    slim = WP.strip_pack_clips(golden)
    assert _ids(slim) == [c for c in _ids(golden) if c not in moved]
    assert not [c for c in _ids(slim) if c // 10000 in _pack_groups()]
    for clip in _ids(slim):
        assert clip_bytes(slim, clip) == clip_bytes(golden, clip)
