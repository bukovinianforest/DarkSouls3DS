"""Spell, self-effect and resource-item tables: generated from the game, equal to the committed headers."""
from pathlib import Path
import pytest
from dsconv.gameplay import player_magic as PM
from dsconv.gameplay import player_resources, self_effects

SRC = Path(__file__).resolve().parents[2] / "src/gameplay"


def test_spell_tables(game_dir):
    data = PM.extract(game_dir)
    assert PM.header(data) == (SRC / "character/magic_source_tables.h").read_text()


def test_every_spell_has_one_kind():
    groups = (PM.SHOTS, PM.BURSTS, PM.SELF_SPELLS, PM.WEAPON_BUFFS, PM.ORBS, PM.FLOWS, PM.RETURNS)
    assert sorted(s for g in groups for s in g) == list(PM.SPELLS) and len(set(PM.SPELLS)) == len(PM.SPELLS)


def test_soul_masses_are_the_shot_of_their_child(game_dir):
    data = PM.extract(game_dir)
    assert data["orbs"] == [dict(spell=s, count=5, life=120.0, eye=10.0, wide=50, high=60) for s in (3040, 3050, 3740)]
    spell = next(s for s in data["spells"] if s["id"] == 3040)
    assert (spell["bullet"], spell["attack"], spell["magic"], spell["homing"]) == (3050, 10050, 95.0, 20.0)


def test_flows_of_up_to_three_bullets(game_dir):
    data = PM.extract(game_dir)
    flows = {f["spell"]: f for f in data["flows"]}
    spells = {s["id"]: s for s in data["spells"]}
    assert sorted(flows) == sorted(PM.FLOWS)
    # Fire Tempest rises out of the ground around the caster, Fire Surge goes on at the hand.
    assert (flows[4040]["placed"], flows[4040]["count"], spells[4040]["magic"], spells[4040]["fire"]) == (True, 3, 0.0, 390.0)
    assert flows[4050]["interval"] > 0 and not flows[4050]["placed"]
    # Chaos Fireball: the blast, then lava with an attack of its own; the mists only touch.
    assert (spells[4500]["attack"], flows[4500]["after"]["attack"], flows[4500]["after_from"]) == (13030, 13040, 2)
    assert [flows[s]["effect"] for s in (4200, 4210, 4220, 4360)] == [1200, 1210, 1220, 630] and spells[4200]["attack"] == 0
    assert flows[4200]["colour"] and flows[3520]["lure"] > 0 and not flows[3520]["effect"]
    assert (data["retort"]["attack"], data["retort"]["blast"]) == (17000, 4.0)


def test_every_cast_winds_up_first(game_dir):
    data = PM.extract(game_dir)
    assert data["skill"] == (20, 45)
    clips = {c["clip"]: c for c in data["clips"]}
    arrow = clips[6300 + 100]
    assert (arrow["wind"], round(arrow["soonest"], 3), round(arrow["latest"], 3)) == (6200, .333, 1.9)
    assert all(c["wind"] for c in data["clips"])
    # Only Fire Surge is held: its last clip lets go.
    assert {c["motion"] for c in data["clips"] if c["release"]} == {23}


def test_new_effects_on_the_caster(game_dir):
    rows = {r["source"]: r for r in self_effects.extract(game_dir)["effects"]}
    assert rows[4300]["iron"] and rows[3530]["mend"] == 150 and rows[5810]["area"] == 10.0
    assert (rows[3300]["slot"], round(rows[3300]["stability"], 3)) == (2, 1.2)


def test_spells_that_hide_and_light(game_dir):
    rows = {r["source"]: r for r in self_effects.extract(game_dir)["effects"]}
    hidden, disguise, light = rows[3410], rows[3550], rows[3500]
    assert (hidden["duration"], hidden["sight"], hidden["hearing"], hidden["walk"], hidden["slot"]) == (30.0, 90, 0, False, 0)
    # Chameleon: bullet 2700 -> 2710 puts effects 1500 and 1510 on the caster, both without an end.
    assert (disguise["duration"], disguise["sight"], disguise["hearing"], disguise["walk"], disguise["state"]) == (-1.0, 100, 100, True, 95)
    assert (light["duration"], light["sight"], light["slot"], light["state"]) == (300.0, 0, 1, 147)


def test_self_effects(game_dir):
    data = self_effects.extract(game_dir)
    assert self_effects.header(data) == (SRC / "progression/effect_source_tables.h").read_text()


def test_resource_items(game_dir):
    data = player_resources.extract(game_dir)
    assert player_resources.header(data) == (SRC / "progression/player_source_tables.h").read_text()


def test_oolacile_sorceries(game_dir):
    """3720 Dark Bead: 7 pellets, 6 degrees apart, gravity 1.5 then 9.8; 3730 Dark Fog: a cloud touching with 1230; 3740 Pursuers."""
    data = PM.extract(game_dir)
    spells = {s["id"]: s for s in data["spells"]}
    bead = spells[3720]
    assert (bead["pellets"], bead["fan"], bead["gravity"], bead["far_gravity"], bead["range"]) == (7, 6.0, 1.5, pytest.approx(9.8), 15.0)
    assert all(s["pellets"] == 1 and s["fan"] == 0 and s["far_gravity"] < 0 for i, s in spells.items() if i != 3720)
    flows = {f["spell"]: f for f in data["flows"]}
    assert (flows[3730]["effect"], spells[3730]["bullet"], spells[3730]["child"], spells[3730]["attack"]) == (1230, 14200, 14210, 0)
    assert (spells[3740]["bullet"], spells[3740]["attack"], spells[3740]["homing"], spells[3740]["kind"]) == (14310, 27000, 240.0, 4)
