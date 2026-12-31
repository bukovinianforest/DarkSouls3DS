"""Clips and numbers of the reactions to blows: thinned keys, bounce clips, the generated table and its ids."""
import json
import os
import re
import shutil
from pathlib import Path

import pytest

from dsconv import formats as F
from dsconv import weapon_packs as W
from dsconv.animation_patch import thin_animations
from dsconv.gameplay import bounce_clips as B
from dsconv.gameplay import impact as I
from test_weapon_pack_split import clip_bytes, clip_dsa

SRC = Path(__file__).resolve().parents[2] / "src/gameplay"
GAME = Path(os.environ.get("DS_SOURCE_ROOT", "/nonexistent"))


def anims(data):
    return {a[0]: a for a in F.read_character(data).section("ANIM", F.CHAR_ANIM)}


def test_header_names_the_packs_the_converter_writes():
    text = (SRC / "character/hit_reactions.h").read_text()
    assert re.search(rf"kReactionPack={W.REACTION_PACK},kDeathPack={W.DEATH_PACK};", text)
    clips = re.search(r"kDeathClips\[\]=\{([\d,]+)\}", text).group(1)
    assert tuple(map(int, clips.split(","))) == W.DEATH_CLIPS
    assert W.DEATH_PACK + len(W.DEATH_CLIPS) <= 199       # the next ids in use


def test_every_weapon_held_in_both_hands_has_its_guard_pack():
    text = (SRC / "combat/equipment_combat.h").read_text()
    assert re.search(rf"kTwoHandGuardPack={W.TWO_HAND_GUARD_PACK};", text)
    named = tuple(map(int, re.findall(r"stance==(\d+)", text)))
    assert named == W.TWO_HAND_GUARD_STANCES
    data = json.loads((SRC.parents[1] / W.EQUIPMENT_DATA).read_text())
    motion = {row["id"]: row["motion"] for row in data["equipment"]}
    # Bows and crossbows (44, 46) have no guard; a shield (47, 48) keeps its own.
    stances = {r["two_hand_stance"] for r in data["hand_rules"] if r["two_hand"] and motion[r["id"]] not in (41, 44, 46, 47, 48)}
    assert stances == set(W.TWO_HAND_GUARD_STANCES)
    packs = {W.TWO_HAND_GUARD_PACK + s for s in W.TWO_HAND_GUARD_STANCES}
    assert not packs & {W.ROLL_PACK, W.SPARE_PACK, W.REACTION_PACK, *W.GUIDE_PACKS}


@pytest.mark.skipif(not GAME.exists(), reason="needs the game")
def test_guard_packs_hold_the_six_clips(tmp_path):
    base = tmp_path / "base.dsa"
    bundle = Path(os.environ.get("DS_BUNDLE_MAPS", "/nonexistent")).parent / "chars/c0000/c0000.dsa"
    if not bundle.is_file():
        pytest.skip("needs a converted player")
    shutil.copy(bundle, base)
    for stance, path in zip(W.TWO_HAND_GUARD_STANCES, W.convert_guard_packs(GAME, tmp_path, base_dsa=base)):
        assert path.name == f"wp_a{W.TWO_HAND_GUARD_PACK + stance}.dsa"
        assert sorted(anims(path.read_bytes())) == [stance * 10000 + c for c in W.TWO_HAND_GUARD_CLIPS]
        shipped = bundle.parent / path.name
        assert not shipped.is_file() or shipped.read_bytes() == path.read_bytes()


def test_thinning_keeps_length_events_and_motion():
    base = clip_dsa([(2000, 31, 2), (2001, 61, 1)])
    thin = thin_animations(base, 15.0, 0.0)
    for ident, frames in ((2000, 16), (2001, 31)):
        was, now = anims(base)[ident], anims(thin)[ident]
        assert now[1] in (frames, frames + 1) and now[4] == was[4]
        assert now[3] == pytest.approx((now[1] - 1) / now[4])
        assert clip_bytes(thin, ident)[2:] == clip_bytes(base, ident)[2:]
    assert F.read_character(thin).section("VDAT") == F.read_character(base).section("VDAT")


def test_thinning_named_clips_leaves_the_others_byte_for_byte():
    base = clip_dsa([(3000, 31, 2), (3500, 31, 1)])
    thin = thin_animations(base, 15.0, 0.0, {3500})
    assert clip_bytes(thin, 3000) == clip_bytes(base, 3000)
    assert anims(thin)[3500][1] < anims(base)[3500][1]


def test_thinning_shares_equal_clips():
    base = clip_dsa([(2000, 31, 0), (32000, 31, 0)])       # the helper's keys repeat every 30000 ids
    thin = thin_animations(base, 15.0, 0.0)
    assert anims(thin)[2000][6] == anims(thin)[32000][6]
    assert len(F.read_character(thin).section("KEYS")[0]) < len(F.read_character(base).section("KEYS")[0]) / 3


def test_attacks_leave_out_the_ordinary_row():
    plain = dict(knockbackDist=0, guardAtkRate=100, spAttribute=0)
    rows = {1: plain, 2: dict(plain, knockbackDist=1.5), 3: dict(plain, guardAtkRate=30), 4: dict(plain, spAttribute=2)}
    assert I.attacks(rows, "guardAtkRate") == [(2, 150, 100, 0), (3, 0, 30, 0), (4, 0, 100, 1)]
    with pytest.raises(ValueError, match="do not fit"):
        I.attacks({5: dict(plain, knockbackDist=700)}, "guardAtkRate")


def test_a_weapon_family_has_one_strength():
    row = dict(attackBaseRepel=40, guardBaseRepel=10)
    assert I.weapons({201000: row, 201100: row, 202000: dict(row, attackBaseRepel=5)}) == [(201, 40, 10), (202, 5, 10)]
    with pytest.raises(ValueError, match="differs"):
        I.weapons({201000: row, 201100: dict(row, guardBaseRepel=11)})


def test_shield_strength_counts_only_what_guards():
    rows = {1: dict(guardBaseRepel=65, enableGuard=1), 2: dict(guardBaseRepel=90, enableGuard=0)}
    assert B.strongest_shield(rows) == 65


@pytest.mark.skipif(not (GAME / "param").exists(), reason="DS_SOURCE_ROOT: the installed game")
def test_the_table_is_what_the_game_says(tmp_path):
    out = tmp_path / "impact_source_tables.h"
    shutil.copy(SRC / "combat/equipment_source_tables.h", tmp_path)       # the moves whose rows it takes
    assert I.main(["--game-dir", str(GAME), "--output", str(out)]) == 0
    assert out.read_bytes() == (SRC / "combat/impact_source_tables.h").read_bytes()
