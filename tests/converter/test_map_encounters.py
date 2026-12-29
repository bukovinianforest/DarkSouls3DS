"""Enemies of a map without a hand-written module: the first-visit state of the event scripts, one behavior set per model
file, and the Depths extracted from the game files (skipped when they are absent)."""
import struct

import pytest

from dsconv import formats as F
from dsconv.gameplay import map_encounters as M, people as H

EVENTS = '''
def Constructor():
    """docstring"""
    Event_1(0, character=10, flag=500)
    Event_1(1, character=11, flag=501)
    Event_2(0, 12)
    Event_3(0, 13)
    EnableFlag(501)
    Event_1(2, 14, flag=501)
    if Client():
        DisableCharacter(15)
    if UnknownTest(3):
        DisableCharacter(16)
    Event_4(0, 17)

def Event_1(_, character: int, flag: int):
    if FlagEnabled(flag):
        return
    DisableCharacter(character)
    MAIN.Await(FlagEnabled(flag))
    EnableCharacter(character)

def Event_2(_, character: int):
    DisableGravity(character)
    DisableCharacterCollision(character)
    DisableAI(character)
    OR_1.Add(CharacterDead(character))
    if OR_1:
        EnableGravity(character)

def Event_3(_, character: int):
    DisableAI(character)
    WaitFrames(1)
    EnableAI(character)

def Event_4(_, character: int):
    if ValueEqual(left=1, right=2):
        Kill(character)
'''


def test_first_visit_runs_events_up_to_their_first_wait():
    visit = M.initial_state(EVENTS)
    flags = {c: M.gate_flags(visit.state.get(c, {})) for c in range(10, 18)}
    assert flags == {10: M.HIDDEN, 11: M.HIDDEN, 12: M.HELD, 13: M.WAITS, 14: 0, 15: 0, 16: 0, 17: 0}
    assert dict(visit.undecided) == {"UnknownTest(3)": 1}


def test_enemy_exclusions():
    enemy = dict(npcType=0, teamType=0)
    assert M.exclusion("c2500", enemy, {}, 0) is None
    assert M.exclusion("c2500", dict(npcType=1, teamType=0), {}, 0) == "boss"
    assert M.exclusion("c2500", dict(npcType=0, teamType=8), {}, 0) == "talking or allied NPC"
    assert M.exclusion("c2500", enemy, {}, 71) == "talking or allied NPC"
    assert M.exclusion("c2500", None, {}, 0) and M.exclusion("c3490", enemy, {}, 0)
    assert M.exclusion("c2500", dict(npcType=0, teamType=8), {}, 71, speaks=True) is None      # the runtime runs its talk


def test_human_exclusions():
    human = dict(entity=6130, talk_id=100613, chara_init=6130)
    assert H.exclusion(human, dict(teamType=2), {100613}) is None
    assert H.exclusion(dict(human, entity=6530), dict(teamType=3), {100613}) == "invader (not part of the port)"
    assert H.exclusion(human, dict(teamType=H.HELPER_TEAM), set()) == "helper without a sign"
    assert H.exclusion(human, dict(teamType=H.HELPER_TEAM), set(), {6130}) is None
    assert H.exclusion(dict(human, chara_init=None), dict(teamType=2), {100613}) == "human without CharaInitParam"


def test_variations_of_one_model_share_a_behavior_set():
    actors = [dict(variation=1)] + [dict(variation=2)] * 3
    behaviors = {1: {100: dict(refType=0, refId=10), 230: dict(refType=1, refId=99)}, 2: {100: dict(refType=0, refId=20)}}
    atk = {10: dict(atkPhys=180, hit0_Radius=0.5), 20: dict(atkPhys=170, hit0_Radius=0.5)}
    main, rows, merged = M.merged_behaviors("c1", actors, behaviors, atk)
    assert main == 2 and rows[100]["refId"] == 20 and rows[230] == dict(refType=1, refId=99, variationId=2)
    assert merged == {1: dict(placements=1, damage_of=2)}
    atk[10]["hit0_Radius"] = 0.7
    with pytest.raises(ValueError, match="differ in the hits of judge 100"):
        M.merged_behaviors("c1", actors, behaviors, atk)


def test_depths_from_the_game_files(game_dir):
    d = M.extract(game_dir, "m10_00_00_00")
    by_part = {a["part"]: a for a in d["actors"]}
    keys = [a["key"] for a in d["actors"]]
    assert len(keys) == 85 and keys == sorted(set(keys)) and len(M.placed(d)) == 71  # with the dragon, its tail, two people, two helpers
    assert {a["entity"] for a in d["actors"] if a["boss"]} == {1000800, 1000801} and not d["undecided"]
    # 11005080 (black world tendency) hides 1000900-1000913, 11005150 1000150-1000152; 11005100 holds the slimes.
    by_entity = {a["entity"]: a for a in d["actors"] if a["entity"] > 0}
    assert all(by_entity[e]["flags"] & M.HIDDEN for e in [*range(1000900, 1000914), *range(1000150, 1000153)])
    # Event 11005150 can show its three again, so they are placed switched off; nothing shows the others offline.
    # The fight's own events show the dragon and its tail.
    assert {a["entity"] for a in M.placed(d) if a["flags"] & M.HIDDEN} == {1000150, 1000151, 1000152, 1000800, 1000801, 6541, 6591}
    assert {a["entity"] for a in d["actors"] if a["flags"] & M.HELPER} == {6541, 6591} and 6562 not in by_entity    # no invader
    assert all(by_entity[e]["flags"] & M.HELD for e in range(1000100, 1000108))
    # Every placed enemy takes the draw groups of its room; its own MSB groups are empty.
    assert all(any(a["draw_groups"]) for a in by_part.values())
    blob = M.pack(d)
    assert blob[:4] == b"DSN1" and struct.unpack_from("<I", blob, 0)[0] == F.ENCOUNTER_MAGIC
    assert M.pack(M.extract(game_dir, "m10_00_00_00")) == blob


def test_a_harmless_splash_does_not_make_a_bite_a_shot():
    """The Hydra's bites also throw water (a Bullet without an attack): they stay melee attacks."""
    from types import SimpleNamespace as S
    from dsconv.gameplay import npc_data as N
    bullet = lambda attack: dict(atkId_Bullet=attack, HitBulletID=0, initVellocity=0.0, accelInRange=0.0, maxVellocity=0.0,
                                 gravityInRange=0.0, dist=0.0, accelOutRange=0.0, gravityOutRange=0.0, life=1.0, hitRadius=2.5,
                                 hitRadiusMax=2.5, shootAngleXZ=0, homingAngle=0, isPenetrate=1)
    tables = {"Bullet": S(rows={50: bullet(0), 51: bullet(7), 52: bullet(7)}), "AtkParam_Npc": S(rows={7: {}})}
    behaviors = {1: dict(refType=0, refId=7), 2: dict(refType=1, refId=50), 3: dict(refType=1, refId=51), 4: dict(refType=1, refId=52)}
    event = lambda kind, judge: S(type=kind, params=struct.pack("<3i", 0, 0, judge))
    bite, splash, spit = event(N.TAE_ATTACK, 1), event(N.TAE_BULLET, 2), event(N.TAE_BULLET, 3)
    source = dict(clips={3000: 0, 3001: 0, 3002: 0}, tae={3000: [splash, bite], 3001: [splash], 3002: [splash, spit, bite]})
    found, shots, rejected, quiet = M.attack_clips(source, 0, behaviors, tables)
    assert found == [3000, 3002] and quiet == [3001] and [s["bullet"] for s in shots] == [51]
    assert [r for r in rejected if r.startswith("3001")] == ["3001: no damaging Bullet 50"]
    # Every bullet of a clip is a shot of it, each named once: the fan of the Moonlight Butterfly is three rows, twice.
    other = event(N.TAE_BULLET, 4)
    found, shots, _, _ = M.attack_clips(dict(clips={3010: 0}, tae={3010: [spit, other, splash, spit, other]}), 0, behaviors, tables)
    assert found == [3010] and [s["bullet"] for s in shots] == [51, 52]


def test_the_attacks_of_what_a_bullet_leaves(game_dir):
    """The pack holds the row of the blast beside that of the bolt: 35310 of the Hydra and its child 35360."""
    lake = M.extract(game_dir, "m13_02_00_00")
    hydra = next(a for a in lake["actors"] if a["entity"] == 1320700)
    heads = [s["bullet"] for s in hydra["shots"] if s["clip"] == 3003]
    assert sorted(heads) == list(range(35303, 35310)) and len({s["dummy"] for s in hydra["shots"] if s["clip"] == 3003}) == 7
    bullets = lake["tables"]["Bullet"].rows
    assert {bullets[35310]["atkId_Bullet"], bullets[35360]["atkId_Bullet"]} <= {a["id"] for a in lake["attacks"]}
    assert M.bullet_attacks(lake["tables"], 35310) == {bullets[35310]["atkId_Bullet"], bullets[35360]["atkId_Bullet"]}


def test_blows_without_a_row_are_no_attacks(game_dir):
    """The serpents' blows name nine AtkParam_Npc rows that do not exist: an enemy without a blow would be taken off the map."""
    from types import SimpleNamespace as S
    tables = {"AtkParam_Npc": S(rows={7: {}})}
    blow = lambda ref: dict(refType=0, refId=ref)
    assert not M.strikes({1: blow(533000), 2: blow(533001), 3: dict(refType=1, refId=7)}, tables)
    assert M.strikes({1: blow(533000), 2: blow(7)}, tables)
    kaathe = [a for a in M.extract(game_dir, "m16_00_00_00")["actors"] if a["model"] == "c5330"]
    assert kaathe and all(not a["attacks"] and a["flags"] & M.SPEAKER for a in kaathe)


def test_batch_two_from_the_game_files(game_dir):
    """The nests of Blighttown, the heads of the Hydra that fall silent, and the second motion file it keeps clips in."""
    from dsconv.character import motion_archives
    swamp = M.extract(game_dir, "m14_00_00_00")
    assert [(e["entity"], len(e["keys"])) for e in swamp["spawners"]] == [(1403000, 2), (1403001, 2), (1403002, 2)]
    assert len(M.placed(swamp)) <= M.MAX_PLACED and {a["entity"] for a in swamp["actors"] if a["boss"]} == {1400800}
    lake = M.extract(game_dir, "m13_02_00_00")
    hydra = next(a["key"] for a in lake["actors"] if a["entity"] == 1320700)
    assert lake["mutes"] and {m[0] for m in lake["mutes"]} == {hydra} and not lake["undecided"]
    first, later = motion_archives("c3530")
    assert (game_dir / "chr" / first).is_file() and (game_dir / "chr" / later).is_file()


def test_the_effect_of_a_script_is_an_animation_set_too():
    """Sif limps by the event script alone; the frog-ray's second set works only where its effect is awake: in water."""
    row = lambda category, offset, state=0: dict(spCategory=category, animIdOffset=offset, stateInfo=state)
    effects = {5400: row(100, 0), 5401: row(100, 10000), 5105: row(0, 10000, M.WET_STATE), 5600: row(0, 10000), 9: row(0, 0)}
    npc = lambda *own: dict(animIdOffset=0, **{f"spEffectID{k}": (*own, *(-1,) * 8)[k] for k in range(8)})
    still = dict(clips={0, 10000}, tae={})
    assert M.stances(still, npc(9), effects) == ([], [])
    assert M.stances(still, npc(9), effects, {5401, 9}) == ([dict(effect=5401, offset=10000, initial=0, wet=0)], [])
    assert M.stances(still, npc(5105), effects) == ([dict(effect=5105, offset=10000, initial=0, wet=1)], [])
    with pytest.raises(ValueError, match="two effects"):
        M.stances(still, npc(5400, 5401), effects)


def test_batch_three_from_the_game_files(game_dir):
    """Darkroot: three fights without a map of their own, and what their clips and the event script give them."""
    wood = M.extract(game_dir, "m12_00_00_00")
    by_entity = {a["entity"]: a for a in wood["actors"]}
    sif, butterfly, hydra = (by_entity[e] for e in (1200800, 1200801, 1200010))
    assert {a["entity"] for a in wood["actors"] if a["boss"]} == {1200800, 1200801, 1200010}
    # Event 11205396 gives Sif its second set; the butterfly's clips change its own.
    assert [(s["effect"], s["offset"]) for s in sif["stances"]] == [(5401, 10000)]
    assert [(s["effect"], s["offset"]) for s in butterfly["stances"]] == [(5400, 0), (5401, 10000)]
    assert {10000, 10200, *range(13000, 13005)} <= set(M.model_clips(wood, "c5210"))
    assert {10000, 12200, 12250, 13000, 13001, 7000, 7001} <= set(M.model_clips(wood, "c3230"))
    assert butterfly["flags"] & M.FLIES and not (sif["flags"] | hydra["flags"]) & M.FLIES
    assert any(a["flags"] & M.SETTLES for a in wood["actors"])
    assert not any(a["flags"] & M.SETTLES and a["flags"] & (M.FLIES | M.BOSS | M.HELD | M.HIDDEN) for a in wood["actors"])
    assert wood["heals"] == [(5444, pytest.approx(.001), pytest.approx(.2), pytest.approx(1))]
    assert (sif["boss"]["flag"], sif["boss"]["souls"], butterfly["boss"]["flag"], butterfly["boss"]["souls"]) == (5, 40000, 11200900, 10000)
    # The hydra's event waits for its death or for that of its seven necks.
    assert (hydra["boss"]["flag"], hydra["boss"]["name"], hydra["souls"]) == (11200801, -1, 5000)
    assert [m for m in wood["mutes"] if m[0] == 1200010] == [(1200010, 5429 + k, k) for k in range(1, 8)]
    frogs = [a for a in wood["actors"] if a["model"] == "c3410"]
    assert len(frogs) == 5 and all(a["stances"] == [dict(effect=5105, offset=10000, initial=0, wet=1)] for a in frogs)
    assert frogs[0]["attacks"] == [3000, 3001, 3002, *range(13000, 13005)]
    file = F.read_container(M.pack(wood), F.ENCOUNTER_MAGIC, F.ENCOUNTER_VERSION)
    assert [r[0] for r in file.section("HEAL", F.ENCOUNTER_HEAL)] == [5444]
    assert {r[3] for r in file.section("STNC", F.ENCOUNTER_STANCE) if r[1] == 5105} == {2}


def test_a_spawner_larger_than_its_record_is_refused():
    def pack(places, characters):
        spawner = dict(entity=1403000, limit=8, most=2, least_new=1, most_new=1, least_wait=1.0, most_wait=2.0, initial=0,
                       places=[(1.0, 2.0, 3.0, 0.5, 1.0, 2.0)] * places, keys=list(range(1, characters + 1)))
        return M.pack(dict(actors=[], places=[], attacks=[], projectiles=[], mutes=[], rates={}, heals=[], behaviors_used=[], spawners=[spawner]))
    row, = F.read_container(pack(4, 32), F.ENCOUNTER_MAGIC, F.ENCOUNTER_VERSION).section("SPWN", F.ENCOUNTER_SPAWNER)
    assert row[8:10] == (4, 32) and row[10 + 24:] == tuple(range(1, 33))
    for places, characters in ((5, 1), (1, 33)):
        with pytest.raises(ValueError, match=f"spawner 1403000: {places} places and {characters} characters"):
            pack(places, characters)


def neutral_effect(**changed) -> dict:
    """An SpEffectParam row that multiplies nothing, but for `changed`."""
    fields = [k for keys in M.RATE_FIELDS.values() for k in keys] + list(M.UNREVIEWED_RATES)
    return {**dict.fromkeys(fields, 1.0), **dict.fromkeys(M.UNREVIEWED_ADDS, 0), **changed}


def test_standing_effects_multiply_each_other_and_round_down():
    effects = {7: neutral_effect(maxHpRate=2.2, physicsAttackPowerRate=1.5), 8: neutral_effect(maxHpRate=2.0, fireDamageCutRate=0.0)}
    npc = {f"spEffectID{k}": -1 for k in range(8)}
    assert M.standing_rates(npc, effects) == {} and M.standing_rates({**npc, "spEffectID0": 99}, effects) == {}   # 99: no row
    r = M.standing_rates({**npc, "spEffectID4": 7, "spEffectID6": 8}, effects)
    assert r["attack"] == [1.5, 1, 1, 1] and r["taken"] == [1, 0, 1] and r["attack_stamina"] == [1]
    # maxHp = trunc(4.4f * 53): 233.2; never less than 1 (native 0x3208AC).
    assert M.whole(53, r["health"][0]) == 233 and M.whole(0.1, 1, 1) == 1 and M.whole(0.1, 1) == 0
    # A rate the original leaves out of the product, because it is not above zero (0x406B70, 0x402C00).
    assert M.standing_rates({**npc, "spEffectID0": 1}, {1: neutral_effect(maxHpRate=0.0, maxStaminaRate=-1.0)}) == {}
    for bad in (dict(slashDamageCutRate=0.5), dict(physicsAttackPower=10), dict(bGameClearBonus=1)):
        with pytest.raises(ValueError, match="unreviewed"):
            M.standing_rates({**npc, "spEffectID0": 1}, {1: neutral_effect(**bad)})


def test_defence_against_a_kind_of_blow_is_a_percentage():
    npc = dict(def_phys=81, def_slash=25, def_blow=-25, def_thrust=0, def_mag=61, def_fire=81, def_thunder=61)
    assert [round(x, 3) for x in M.npc_defense(npc)] == [81, 60.75, 101.25, 81, 61, 81, 61]


def scaled(d: dict, entity: int, attack: int | None = None):
    """(health, neutral defence, physical and stamina damage of an attack it deals) of a character of an extracted map."""
    a = next(a for a in d["actors"] if a["entity"] == entity)
    rates = d["rates"].get(a["npc"], M.NO_RATES)
    row = next((r for r in d["attacks"] if r["id"] == attack), None)
    return (a["hp"], round(a["defense"][0], 2), *((round(row["physical"] * rates["attack"][0], 2),
            round(row["stamina"] * rates["attack_stamina"][0], 2)) if row else ()))


def test_area_scaling_of_finished_maps(game_dir):
    """By hand from NpcParam, SpEffectParam 7004, 7008, 7012, 7100 and AtkParam_Npc."""
    depths = M.extract(game_dir, "m10_00_00_00")
    # c2660: 480 x 1.4, 81 x 1.67, 290 x 1.375; 1000905 is a black phantom too: x 2.0, x 1.2, x 1.8.
    assert scaled(depths, 1000090, 266006)[:3] == (672, 135.27, 398.75)
    assert scaled(depths, 1000905, 266006)[:3] == (1344, 162.32, 717.75)
    # Gaping Dragon 2589 x 1.8 = 4660.2; its cough 98 x 1.8.
    assert scaled(depths, 1000800, 52600)[:3:2] == (4660, 176.4)
    swamp = M.extract(game_dir, "m14_00_00_00")
    quelaag = next(a for a in swamp["actors"] if a["entity"] == 1400800)
    assert quelaag["hp"] == 3139 and swamp["rates"][quelaag["npc"]]["taken"] == [1, 0, 1]     # 1744 x 1.8; no fire harms her (5150)
    # The dart of the bullet 33800: 100 x 1.8 and 40 x 1.38 stamina.
    sniper = next(a for a in swamp["actors"] if a["model"] == "c3380")
    assert (sniper["hp"], round(100 * swamp["rates"][sniper["npc"]]["attack"][0], 2),
            round(40 * swamp["rates"][sniper["npc"]]["attack_stamina"][0], 2)) == (124, 180, 55.2)
    lake = M.extract(game_dir, "m13_02_00_00")
    hydra = next(a for a in lake["actors"] if a["entity"] == 1320700)
    assert hydra["hp"] == 3864 and M.whole(270, lake["rates"][hydra["npc"]]["health"][0]) == 621      # 1680 and a head's 270, x 2.3
    assert scaled(lake, 1320700, 35310) == (3864, 294.84, 550, 313.2)                          # water ball 250 x 2.2, 180 x 1.74
    npcs = F.read_container(M.pack(lake), F.ENCOUNTER_MAGIC, F.ENCOUNTER_VERSION).section("NPCS", F.ENCOUNTER_NPC)
    assert next(r for r in npcs if r[2] == 1320700)[28] == 3864
    rates = F.read_container(M.pack(lake), F.ENCOUNTER_MAGIC, F.ENCOUNTER_VERSION).section("RATE", F.ENCOUNTER_RATES)
    assert [r[0] for r in rates] == sorted(lake["rates"]) and all(r[1] > 1 for r in rates)


def test_sif_has_the_health_of_the_original(game_dir):
    garden = M.extract(game_dir, "m12_00_00_00", every_boss=True)
    assert next(a["hp"] for a in garden["actors"] if a["entity"] == 1200800) == 3432          # 1560 x 2.2


def test_people_carry_their_rates_and_hand_written_maps_none(game_dir):
    depths = M.extract(game_dir, "m10_00_00_00")
    helper = depths["rates"][next(a["npc"] for a in depths["actors"] if a["entity"] == 6591)]     # 7700: a summoned helper
    assert [round(v[0], 2) for v in (helper["health"], helper["attack"], helper["defense"], helper["stamina"])] == [1.85, 1.15, 1.85, 1]
    for name in ("m10_01_00_00", "m10_02_00_00"):
        d = M.extract(game_dir, name)
        rows = {a["npc"]: a["npc_row"] for a in d["actors"] if not a["human"]}
        assert d["rates"] == {} and all(a["hp"] == a["npc_row"]["hp"] for a in d["actors"] if not a["human"]) and rows


def test_ways_and_falls(game_dir):
    """Permissions of NpcThinkParam, fall damage of NpcParam and the falling clips of the model (KB gameplay_semantics 295, 296)."""
    d = M.extract(game_dir, "m12_00_00_00")
    by_entity = {a["entity"]: a for a in d["actors"]}
    cat, butterfly = by_entity[1200350]["flags"], by_entity[1200801]["flags"]
    assert cat & M.WAYS and cat & M.DROPS and cat & M.NAV_EDGE and cat & M.NAV_LARGE and not cat & (M.NAV_HOLE | M.NAV_WALL)
    assert not butterfly & M.DROPS                        # it flies
    assert not set(M.FALLING) & set(M.model_clips(d, "c5360"))    # it falls in the clip it plays


def test_undying_skeletons_are_flagged_by_their_effects(game_dir):
    """An NpcParam effect with stateInfo 143 makes its actor undying; the revival clips come with it (enemyCommon.esd, model c2900)."""
    d = M.extract(game_dir, "m13_00_00_00")
    undying = {a["model"] for a in d["actors"] if a.get("undying")}    # people rows carry no flag
    assert "c2900" in undying and "c2910" not in undying
    assert set(M.REVIVAL) & set(M.model_clips(d, "c2900")) and not set(M.REVIVAL) & set(M.model_clips(d, "c2910"))


def test_no_burg_soldier_names_a_clip_the_burg_c2500_file_lacks(game_dir):
    # One attack clip that the model file lacks withdraws the whole enemy (six ambush soldiers were never there).
    rows = [a for a in M.extract(game_dir, "m10_01_00_00")["actors"] if a["model"] == "c2500"]
    assert rows
    assert not [a["part"] for a in rows if 3009 in a["attacks"]]
