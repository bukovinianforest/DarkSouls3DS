"""Weapon-class moveset source tables (stage 1): override rule, left-hand clips, criticals.

The gamedata checks read an extracted `gamedata.sqlite` (DS3DS_GAMEDATA) and skip when it is
absent; the rest runs on the committed tables alone.
"""
import json
import os
import re
import sqlite3
from pathlib import Path

import pytest

from dsconv.gameplay import weapon_class_source as wcs
from dsconv.gameplay.weapon_class_extract import LANTERN_GROUP

ROOT = Path(__file__).resolve().parents[2]
GAMEDATA = Path(os.environ["DS3DS_GAMEDATA"]) if os.environ.get("DS3DS_GAMEDATA") else None
MOTION_HEADER = ROOT / "src" / "gameplay" / "combat" / "equipment_source_tables.h"


@pytest.fixture(scope="module")
def gamedata():
    if GAMEDATA is None or not GAMEDATA.exists():
        pytest.skip("research gamedata.sqlite not available")
    db = sqlite3.connect(f"file:{GAMEDATA}?mode=ro", uri=True)
    yield db
    db.close()


def _params(db, param):
    return {rid: json.loads(js) for rid, js in
            db.execute("SELECT row_id, data_json FROM params WHERE param=?", (param,))}


def _array_rows(text, array):
    body = text[text.index(array + "[]"):]
    lines = body[:body.index("\n};")].split("\n")[1:]
    return [[f.strip() for f in re.sub(r"\{[^{}]*\}", "x", line.strip()[1:-2]).split(",")]
            for line in lines if line.strip().startswith("{")]


def _existing_motion_rows():
    """(weapon, logical, clip) of every weapon: kEquipment motion_first/motion_count select its rows
    (weapons with the same rows share them)."""
    text = MOTION_HEADER.read_text()
    names = re.findall(r"(\w+)(?:\[\d+\])?\s*[,;]", re.search(r"struct Equipment \{(.*?)\};", text).group(1))
    motions = _array_rows(text, "kPlayerMotions")
    rows = []
    for item in _array_rows(text, "kEquipment"):
        assert len(item) == len(names)
        first, count = (int(item[names.index(n)]) for n in ("motion_first", "motion_count"))
        rows += [(int(item[0]), int(m[4]), int(m[0])) for m in motions[first:first + count]]
    return rows


def test_class_groups_and_enabled_groups():
    assert wcs.CLASS_GROUPS[30] == (700000, 701000, 703000, 704000, 705000)
    assert wcs.ENABLED_GROUPS == (20, 23, 25, 26, 27, 28, 29, 30, 32, 33, 35, 36, 38, 42,
                                  43, 44, 46, 47, 48)
    # The Dark Hand has no mesh: no row, no pack.
    assert set(wcs.UNSUPPORTED_WEAPONS) == {904000}
    assert not set(wcs.UNSUPPORTED_WEAPONS) & {w for g in wcs.CLASS_GROUPS for w in wcs.class_weapons(g)}
    assert wcs.class_weapons(30) == wcs.CLASS_GROUPS[30]
    assert set(wcs.ENABLED_GROUPS) <= set(wcs.CLASS_GROUPS)
    for group, weapons in wcs.CLASS_GROUPS.items():
        assert weapons == tuple(sorted(weapons))
        for weapon in weapons:
            assert wcs.WEAPONS[weapon].motion == group


def test_source_clip_examples():
    assert wcs.source_clip(202000, 3000) == 233000      # Broadsword light: a23
    assert wcs.source_clip(202000, 3300) == 533300      # Broadsword heavy: a53 overrides
    assert wcs.source_clip(211000, 4300) == 584300      # Drake two-handed heavy: a58 own TAE
    assert wcs.source_clip(211000, 3300) == 583300      # a58_3300 is a full import of a53_3300
    assert wcs.resolved_clip(211000, 3300) == 533300
    assert wcs.source_clip(700000, 3000) == 1023000     # Hand Axe light: a102 overrides a30
    assert wcs.source_clip(701000, 3000) == 303000
    assert wcs.source_clip(601000, 3800) is None        # a27 has no plunge clip
    assert wcs.source_clip(1100000, 5000) == 385000     # a108 has no left-hand clip


def test_pack_groups():
    assert wcs.pack_groups(30) == (30, 102, 125)     # Hand Axe a102, Gargoyle Tail Axe a125
    assert wcs.pack_groups(30)[0] == 30
    assert wcs.pack_groups(23) == (23, 53, 58)
    assert wcs.pack_groups(20) == (20, 72)
    assert wcs.pack_groups(28) == (28,)


def test_left_hand_and_parry_tables():
    for group in wcs.CLASS_GROUPS:
        assert wcs.LEFT_HAND_CLIPS[group] == (5000, 5002, 5003)
    assert set(wcs.LEFT_HAND_CLIPS[23]) <= set(wcs.LOGICAL_CLIPS)
    assert {100000, 103000, 400000, 601000, 1450000} <= wcs.PARRY_WEAPONS
    assert not {202000, 211000, 700000, 1100000} & wcs.PARRY_WEAPONS
    assert wcs.source_clip(100000, 5100) == 205100


def test_existing_motion_rows_reproduced():
    """Every kPlayerMotions (weapon, logical) -> clip pair of the 8 pre-stage-1 swords, under the
    generator's clip convention for them (melee_equipment.py: import-resolved clip for motion 23,
    requested clip for 20/28). The only differences are the documented DEMAKE_MOTION_DIVERGENCES.
    Weapons added by stage 1 store the requested clip (source_clip)."""
    from dsconv.player import PLAYER_EQUIPMENT
    legacy = {w for w, _, _ in PLAYER_EQUIPMENT}
    rows = _existing_motion_rows()
    # Left-hand rows (task 9) of every left-equippable weapon store the requested source clip.
    left = [r for r in rows if r[1] in wcs.LEFT_HAND_SELECTOR]
    assert left and all(wcs.source_clip(weapon, logical) == clip for weapon, logical, clip in left)
    rows = [r for r in rows if r[1] not in wcs.LEFT_HAND_SELECTOR]
    new = [r for r in rows if r[0] not in legacy]
    rows = [r for r in rows if r[0] in legacy]
    assert len(rows) == 8 * 25
    assert all(wcs.source_clip(weapon, logical) == clip for weapon, logical, clip in new)
    assert {w for w, _, _ in new} <= {w for g in wcs.ENABLED_GROUPS for w in wcs.CLASS_GROUPS[g]}
    mismatches = {}
    for weapon, logical, clip in rows:
        assert wcs.source_clip(weapon, logical) is not None
        expected = (wcs.resolved_clip(weapon, logical) if wcs.WEAPONS[weapon].motion == 23
                    else wcs.source_clip(weapon, logical))
        if expected != clip:
            mismatches[(weapon, logical)] = clip
    assert mismatches == wcs.DEMAKE_MOTION_DIVERGENCES


def test_source_clips_exist_in_tae(gamedata):
    tae = {f for (f,) in gamedata.execute("SELECT full_anim_id FROM tae_animations WHERE chr='c0000'")}
    for group, weapons in wcs.CLASS_GROUPS.items():
        for weapon in weapons:
            for logical in wcs.LOGICAL_CLIPS + wcs.PARRY_CLIPS:
                clip = wcs.source_clip(weapon, logical)
                if clip is not None:
                    assert clip in tae, (weapon, logical, clip)
                    assert wcs.resolved_clip(weapon, logical) in tae


def test_tables_match_gamedata(gamedata):
    groups = {}
    full, hkx = {}, {}
    for f, a, h in gamedata.execute("SELECT full_anim_id, imports_all_from, imports_hkx_from "
                                    "FROM tae_animations WHERE chr='c0000' ORDER BY full_anim_id"):
        groups.setdefault(f // 10000, []).append(f % 10000)
        if a:
            full[f] = a
        if h:
            hkx[f] = h
    for group, clips in wcs.GROUP_CLIPS.items():
        assert clips == tuple(groups[group]), group
        for clip in clips:
            fid = group * 10000 + clip
            assert wcs.FULL_IMPORTS.get(fid) == full.get(fid), fid
            assert wcs.HKX_IMPORTS.get(fid) == hkx.get(fid), fid
    weapons = _params(gamedata, "EquipParamWeapon")
    fields = {"motion": "wepmotionCategory", "special": "spAtkcategory", "variation": "behaviorVariationId",
              "model": "equipModelId", "strength": "properStrength", "dexterity": "properAgility",
              "intelligence": "properMagic", "faith": "properFaith", "physical": "attackBasePhysics",
              "magic": "attackBaseMagic", "fire": "attackBaseFire", "lightning": "attackBaseThunder",
              "strength_scaling": "correctStrength", "dexterity_scaling": "correctAgility",
              "graph": "correctType", "guard": "enableGuard", "parry": "enableParry",
              "left_hand": "leftHandEquipable", "two_hand": "bothHandEquipable",
              "one_hand_motion": "wepmotionOneHandId", "critical_rate": "throwAtkRate"}
    for weapon, facts in wcs.WEAPONS.items():
        row = weapons[weapon]
        for name, field in fields.items():
            want = LANTERN_GROUP if name == "motion" and row["lanternWep"] else row[field]
            assert getattr(facts, name) == want, (weapon, name)
    assert wcs.PARRY_WEAPONS == frozenset(w for w in wcs.WEAPONS if weapons[w]["enableParry"]) - wcs.PARRY_CLIP_IS_ATTACK
    # The elemental weapons of the classes; the rating formula has all four channels.
    assert {w for w, f in wcs.WEAPONS.items() if f.magic or f.fire or f.lightning} == {
        w for w in wcs.WEAPONS if any(weapons[w][k] for k in ('attackBaseMagic', 'attackBaseFire', 'attackBaseThunder'))}


def test_left_hand_and_critical_events_match_gamedata(gamedata):
    events = {}
    for f, t, p in gamedata.execute("SELECT full_anim_id, event_type, params_json FROM tae_events "
                                    "WHERE chr='c0000' AND event_type IN (1, 304, 307) ORDER BY full_anim_id, seq"):
        events.setdefault(f, []).append((t, json.loads(p)))
    behaviors = {(b["variationId"], b["behaviorJudgeId"]): (rid, b)
                 for rid, b in _params(gamedata, "BehaviorParam_PC").items()}
    attacks = _params(gamedata, "AtkParam_Pc")
    for weapon, facts in wcs.WEAPONS.items():
        if weapon in wcs.UNSUPPORTED_WEAPONS:
            continue
        # A shield's own strike (a92_5000: judge 405) has no row in the port's tables.
        # Bows and crossbows strike with nothing: their clips carry TAE2 shots (player_bow).
        for logical in () if facts.motion in (*wcs.SHIELD_GROUPS, *wcs.RANGED_GROUPS) else wcs.LEFT_HAND_CLIPS[facts.motion]:
            clip = wcs.resolved_clip(weapon, logical)
            judges = {p["BehaviorJudgeID"] for t, p in events[clip] if t == 307 and p["PCBehaviorType"] in (2, 128)}   # 128: fists
            assert judges == {wcs.LEFT_HAND_JUDGE}, (weapon, logical, clip)
            assert (facts.variation, wcs.LEFT_HAND_JUDGE) in behaviors
        if weapon in wcs.PARRY_WEAPONS:
            clip = wcs.resolved_clip(weapon, 5100)
            parry = [p for t, p in events[clip] if t == 1 and p["AttackType"] == 64]
            assert [p["BehaviorJudgeID"] for p in parry] == [wcs.PARRY_JUDGE], weapon
        for critical in wcs.CRITICALS.get(weapon, ()):
            # The special category's clip wins when it has the id (Painting Guardian Sword a56_3400).
            assert critical.clip == wcs.resolved_clip(weapon, critical.logical)
            judges = tuple(p["BehaviorJudgeID"] for t, p in events[critical.clip] if t == 304)
            assert judges == critical.judges, (weapon, critical.logical)
            for judge, behavior, attack in zip(critical.judges, critical.behaviors, critical.attacks):
                rid, row = behaviors[(facts.variation, judge)]
                assert (rid, row["refType"], row["refId"]) == (behavior, 0, attack)
                assert attacks[attack]["throwFlag"] == 2
    assert {w for w, f in wcs.WEAPONS.items() if f.motion not in (*wcs.SHIELD_GROUPS, *wcs.RIGGED_GROUPS)} == set(wcs.CRITICALS)
