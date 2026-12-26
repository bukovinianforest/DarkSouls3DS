"""Poison, toxic, bleed and curse: which attacks and bullets carry them, what an outbreak does, and what resists it, on
the player and on the enemies the player's weapons hurt (ailment_source_tables.h).

Native 0x321000 (SHA-256 7316a495...): SpEffectParam.stateInfo 2, 5, 6 and 116 build up kinds 0 to 3. Each kind has its
own tolerance (character +0x418 + 4 * kind, maximum +0x428 + 4 * kind) and is blocked while an effect of the same kind
runs (0x403540). The power is the field of the kind times the attack's scale, truncated, times (1 - guard percentage of
the kind / 100), truncated. At zero the effect starts and the tolerance is full again; every tolerance recovers 5 per
second (0x31DA50). Maximum of the player (0x2DC2D0, 0x35A380): CalcCorrectGraph 110 + kind of Resistance, Resistance,
Endurance and Humanity, plus the armor's resistance, times the worn rates.
A curse's effect turns into SpEffect 33 (state 117, petrified) or 34 (state 136, crystallized): the player dies. Such a
death passes the ordinary Ring of Sacrifice by (0x401DD0, called by 0x362160 with "petrified"), and the next life has
SpEffect 71 (half the maximum HP) while common event 750 holds flag 751. The code that adds effect 71 was not found.
A weapon and an arrow name the effects of their blows in EquipParamWeapon.spEffectBehaviorId0..2: a build-up on the target,
or with effectTargetAttacker one on the wielder, or HP the wielder gains (changeHpPoint < 0) or loses. An enemy resists with
NpcParam.resist_* (its maximum tolerance) and, guarding, *GuardResist. Bosses hold SpEffect 5151 (stateInfo 0,
bloodDamageRate 30) among NpcParam.spEffectID0..7: bleeding costs them 30 percent of what it costs others.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from ..gameparam import scan_gameparam
from .equipment_loadout import ARMOR
from .leveling import f32, graph
from .sources import Sources

KINDS = ("poison", "toxic", "bleed", "curse")
STATE = {2: 0, 5: 1, 6: 2, 116: 3}                                               # stateInfo -> kind
POWER = ("poizonAttackPower", "registIllness", "registBlood", "registCurse")     # SpEffectParam
ARMOR_FIELD = ("resistPoison", "resistDisease", "resistBlood", "resistCurse")    # EquipParamProtector
ARMOR_RATE = ("resistPoisonRate", "resistDiseaseRate", "resistBloodRate", "resistCurseRate")
GUARD_FIELD = ("poisonGuardResist", "diseaseGuardResist", "bloodGuardResist", "curseGuardResist")
GRAPH = 110                                                                      # CalcCorrectGraph of kind 0
HALF_LIFE = 71                                                                   # SpEffectParam: the curse itself
OUTBREAKS = {33: 117, 34: 136}                                                   # replaceSpEffectId -> stateInfo
DEEP_WATER = 4                                                                   # SpEffectParam.moveType
SHOOTER_TOXIC = (3121,)  # Dung Pie (Bullet 150 spEffectIDForShooter): the build-up its thrower gets
COATING_POISON = (3191,)  # Rotten Pine Resin (SpEffect 3190 atkOccurrenceSpEffectId): the build-up of every coated blow; coating_source
BLOW = 142                                                                       # SpEffectParam.stateInfo: each tick deals the blow of behaviorId (native 0x4021A0)


TARGET_RESIST = ("resist_poison", "resist_desease", "resist_blood")             # NpcParam; no player attack curses
TARGET_GUARD = ("poisonGuardResist", "diseaseGuardResist", "bloodGuardResist")


def outbreak(rows: dict, ident: int) -> dict | None:
    """The build-up of one SpEffectParam row, None when it has none."""
    row = rows.get(ident)
    if row is None or row["stateInfo"] not in STATE:
        return None
    kind = STATE[row["stateInfo"]]
    power = int(row[POWER[kind]])
    if power <= 0:
        return None
    if kind == 3:
        if OUTBREAKS.get(row["replaceSpEffectId"]) != rows[row["replaceSpEffectId"]]["stateInfo"]:
            raise ValueError(f"SpEffectParam {ident}: an unreviewed curse")
    elif row["effectEndurance"] <= 0 or row["changeHpPoint"] < 0 or row["changeHpRate"] < 0:
        raise ValueError(f"SpEffectParam {ident}: an unreviewed effect over time")
    return dict(id=ident, kind=kind, power=power, hp=int(row["changeHpPoint"]), hp_rate=f32(row["changeHpRate"]),
                duration=f32(row["effectEndurance"]), interval=f32(row["motionInterval"]))


def extract(game_dir: Path) -> dict:
    src = Sources.open(Path(game_dir))
    tables, report = scan_gameparam(src.root)
    effects = tables["SpEffectParam"].rows
    used: dict[int, dict] = {}

    def carried(ids) -> list[int]:
        found = [e for i in ids if (e := outbreak(effects, int(i)))]
        used.update({e["id"]: e for e in found})
        return [e["id"] for e in found]

    carried(COATING_POISON)
    carried(SHOOTER_TOXIC)
    attacks = [dict(id=i, effects=ids) for i, row in sorted(tables["AtkParam_Npc"].rows.items())
               if not row["disableHitSpEffect"] and (ids := carried(row[f"spEffectId{k}"] for k in range(5)))]
    bullets = [dict(id=i, effects=ids) for i, row in sorted(tables["Bullet"].rows.items())
               if (ids := carried(row[f"spEffectId{k}"] for k in range(5)))]
    if any(len(r["effects"]) > 1 for r in attacks + bullets):
        raise ValueError("two build-ups in one contact")
    rates = tables["ReinforceParamProtector"].rows.values()
    if any(len({r[k] for k in ARMOR_RATE}) > 1 for r in rates):
        raise ValueError("a reinforced piece has a rate of its own for a kind")
    armor = []
    for ident in ARMOR:
        row = tables["EquipParamProtector"].rows[ident]
        if row["partsDmgType"] != 0:
            raise ValueError(f"armor {ident}: hit-part rates")
        values = [f32(row[k]) for k in ARMOR_FIELD]
        if any(values):
            armor.append(dict(id=ident, resist=values))
    root = Path(__file__).resolve().parents[4]
    held = json.loads((root / "data/gameplay/asylum/melee_equipment.json").read_text())["equipment"]
    guards = []
    for ident in sorted(r["id"] for r in held):
        row = tables["EquipParamWeapon"].rows[ident]
        rate = tables["ReinforceParamWeapon"].rows[row["reinforceTypeId"]]
        values = [f32(row[k] * rate[k + "Rate"]) for k in GUARD_FIELD]
        if any(values):
            guards.append(dict(id=ident, resist=values))
    weapons = []
    ammo = json.loads((root / "data/gameplay/asylum/player_bow.json").read_text())["ammunition"]
    for ident in sorted({r["id"] for r in held} | {r["id"] for r in ammo}):
        row = tables["EquipParamWeapon"].rows[ident]
        ids = [i for k in range(3) if (i := int(row[f"spEffectBehaviorId{k}"])) > 0]
        own = [i for i in ids if effects[i]["effectTargetAttacker"]]
        given = [i for i in ids if i not in own]
        blow = dict(id=ident, effects=carried(given), own=carried(own),
                    own_hp=-sum(int(effects[i]["changeHpPoint"]) for i in own if not outbreak(effects, i)))
        if len(blow["effects"]) != len(given) or len(given) > 1 or len(own) > 1:
            raise ValueError(f"weapon {ident}: unreviewed effects {ids}")
        if ids:
            weapons.append(blow)
    targets = []
    for ident, row in sorted(tables["NpcParam"].rows.items()):
        resist = [int(row[k]) for k in TARGET_RESIST]
        worn = [effects[i] for k in range(8) if (i := int(row[f"spEffectID{k}"])) > 0 and i in effects]
        bleed = {int(e["bloodDamageRate"]) for e in worn} - {100} or {100}
        if len(bleed) > 1:
            raise ValueError(f"NpcParam {ident}: two bleed rates")
        if any(resist):
            targets.append(dict(id=ident, resist=resist, guard=[int(row[k]) for k in TARGET_GUARD], bleed=bleed.pop()))
    def burn(ident: int, effect: dict) -> dict:
        """An effect of a floor that strikes whoever stands there: the Demon Ruins' lava."""
        behavior = tables["BehaviorParam"].rows[effect["behaviorId"]]
        attack = tables["AtkParam_Npc"].rows[behavior["refId"]]
        if behavior["refType"] or any(attack[k] for k in ("atkPhys", "atkMag", "atkThun", "atkStam", "dmgLevel")) or not attack["disableGuard"]:
            raise ValueError(f"SpEffectParam {ident}: an unreviewed blow")
        category = int(effect["spCategory"])

        def better(i: int) -> bool:
            return bool(category) and i in effects and effects[i]["spCategory"] == category and \
                effects[i]["categoryPriority"] < effect["categoryPriority"]
        return dict(id=int(behavior["refId"]), fire=attack["atkFire"], attribute=attack["atkAttribute"],
                    undodged=bool(attack["isDisableNoDamage"]), endurance=f32(effect["effectEndurance"]),
                    interval=f32(effect["motionInterval"]), enemies=bool(effect["effectTargetEnemy"] and effect["effectTargetAI"]),
                    rings=[i for i, r in sorted(tables["EquipParamAccessory"].rows.items()) if better(r["refId"])],
                    proof=[i for i, r in sorted(tables["NpcParam"].rows.items())
                           if any(better(int(r[f"spEffectID{k}"])) for k in range(8))])

    floors = []
    for ident, row in sorted(tables["HitMtrlParam"].rows.items()):
        ids = [i for k in range(2) if (i := int(row[f"spEffectIdOnHit{k}"])) > 0]
        deep = [effects[i] for i in ids if effects[i]["moveType"] == DEEP_WATER]
        given = [(i, carried([effects[i]["replaceSpEffectId"]])) for i in ids if effects[i]["replaceSpEffectId"] > 0]
        if len(deep) > 1 or len(given) > 1 or any(not ids for _, ids in given):
            raise ValueError(f"HitMtrlParam {ident}: unreviewed effects {ids}")
        if ids:
            floors.append(dict(id=ident, wade=f32(deep[0]["effectEndurance"]) if deep else 0,
                               effect=given[0][1][0] if given else 0,
                               delay=f32(effects[given[0][0]]["effectEndurance"]) if given else 0,
                               burns=[burn(i, effects[i]) for i in ids if effects[i]["stateInfo"] == BLOW]))
            if len(deep) + len(given) + len(floors[-1]["burns"]) != len(ids):
                raise ValueError(f"HitMtrlParam {ident}: unreviewed effects {ids}")
    dry = [i for i, row in sorted(tables["EquipParamAccessory"].rows.items()) if effects.get(row["refId"], {}).get("spCategory") == 1000
           and not effects[row["refId"]]["moveType"]]
    if effects[HALF_LIFE]["maxHpRate"] != 0.5:
        raise ValueError("an unreviewed curse")
    return dict(schema=1, effects=[used[i] for i in sorted(used)], attacks=attacks, bullets=bullets,
                weapons=weapons, targets=targets, floors=floors, dry_rings=dry,
                natural=[[int(f32(graph(tables["CalcCorrectGraph"].rows[GRAPH + kind], i) + .5)) for i in range(100)]
                         for kind in range(4)],
                armor=sorted(armor, key=lambda r: r["id"]), guards=guards, half_life=effects[HALF_LIFE]["maxHpRate"],
                sources=src.manifest(), param_report=report)


def header(d: dict) -> str:
    def f(value) -> str:
        s = format(float(value), ".9g")
        return s + ("" if "." in s or "e" in s else ".0") + "f"
    row = {e["id"]: i for i, e in enumerate(d["effects"])}
    out = ["// Generated from local DSR by dsconv.gameplay.ailments.", "#pragma once", "#include <cstdint>",
           "namespace ds::gameplay::ailment_source {",
           "enum Kind : uint8_t { " + ", ".join(f"k{k.capitalize()}={i}" for i, k in enumerate(KINDS)) + ", kKinds=4 };",
           "// SpEffectParam: what a contact adds and what breaks out. hp and hp_rate: source points and percent of the",
           "// maximum HP lost every interval. A curse kills at once.",
           "struct Effect { uint32_t id; Kind kind; uint16_t power,hp; float hp_rate,duration,interval; };",
           "inline constexpr Effect kEffects[]={"]
    out += [f"    {{{e['id']},Kind({e['kind']}),{e['power']},{e['hp']},{f(e['hp_rate'])},{f(e['duration'])},{f(e['interval'])}}},"
            for e in d["effects"]]
    out += ["};", "// AtkParam_Npc and Bullet rows with one of them (effect: its kEffects index), sorted by id.",
            "struct Carrier { uint32_t id; uint8_t effect; };"]
    for key in ("attacks", "bullets"):
        rows = [f"{{{r['id']},{row[r['effects'][0]]}}}" for r in d[key]]
        out.append(f"inline constexpr Carrier k{key.capitalize()}[]={{")
        out += ["    " + ",".join(rows[i:i + 8]) + "," for i in range(0, len(rows), 8)] + ["};"]
    index = lambda ids: row[ids[0]] if ids else "kNone"
    out += ["// EquipParamWeapon of the player's weapons and arrows: what a blow or a shot builds up on an enemy and on the",
            "// wielder (kEffects indices), and the HP it gives the wielder.",
            "constexpr uint8_t kNone=255;", "struct Blow { uint32_t id; uint8_t effect,own; int8_t own_hp; };",
            "inline constexpr Blow kBlows[]={"]
    rows = [f"{{{r['id']},{index(r['effects'])},{index(r['own'])},{r['own_hp']}}}" for r in d["weapons"]]
    out += ["    " + ",".join(rows[i:i + 6]) + "," for i in range(0, len(rows), 6)] + ["};"]
    out += ["// NpcParam: the maximum tolerance of an enemy for poison, toxic and bleed, what its guard keeps off in percent, and",
            "// the percentage of a bleeding it loses (SpEffect 5151 of the bosses). All three 0: nothing builds up, left out.",
            "struct Target { uint32_t id; uint16_t resist[3]; uint8_t guard[3],bleed; };",
            "inline constexpr Target kTargets[]={"]
    rows = [f"{{{r['id']},{{{','.join(map(str, r['resist']))}}},{{{','.join(map(str, r['guard']))}}},{r['bleed']}}}" for r in d["targets"]]
    out += ["    " + ",".join(rows[i:i + 4]) + "," for i in range(0, len(rows), 4)] + ["};"]
    out += ["// By Resistance, Resistance, Endurance and Humanity (at most 99).", "inline constexpr uint8_t kNatural[kKinds][100]={"]
    for rows in d["natural"]:
        out.append("    {" + ",".join(map(str, rows)) + "},")
    out += ["};", "// Armor at level 0 and guarding weapons: poison, toxic, bleed, curse. Sorted by id; all four 0: left out.",
            "struct Resistance { uint32_t id; float value[kKinds]; };"]
    for key in ("armor", "guards"):
        out.append(f"inline constexpr Resistance k{key.capitalize()}[]={{")
        rows = [f"{{{r['id']},{{{','.join(map(f, r['resist']))}}}}}" for r in d[key]]
        out += ["    " + ",".join(rows[i:i + 3]) + "," for i in range(0, len(rows), 3)] + ["};"]
    out += ["// HitMtrlParam: what a floor does to whoever stands on it. wade: seconds of deep-water movement after the last",
            "// step in it, 0 without. effect: builds up every time its carrier's `delay` runs out, 0 without.",
            "struct Floor { uint8_t material; float wade; uint32_t effect; float delay; };",
            "inline constexpr Floor kFloors[]={" + ",".join(f"{{{r['id']},{f(r['wade'])},{r['effect']},{f(r['delay'])}}}"
                                                            for r in d["floors"] if r["wade"] or r["effect"]) + "};",
            "// `material`: the collision's own number, the parameter's row is its last two digits (native 0x32B200).",
            "inline const Floor* floor(unsigned material) {for(const auto& f:kFloors)if(f.material==material%100)return &f;return nullptr;}",
            "// Rings of the same effect category with a better priority: deep water does not slow their wearer.",
            "inline constexpr uint32_t kDryRings[]={" + ",".join(map(str, d["dry_rings"])) + "};"]
    burns = [(r["id"], b) for r in d["floors"] for b in r["burns"]]
    rings = {(m, i) for m, b in burns for i in b["rings"]}
    if len({i for _, i in rings}) != 1 or len({m for m, _ in burns}) != 1 or sum(b["enemies"] for _, b in burns) != 1:
        raise ValueError("unreviewed burning floors")
    proof = next(b["proof"] for _, b in burns if b["enemies"])
    out += ["// Floors that strike whoever stands on them (SpEffectParam stateInfo 142): the fire of the AtkParam_Npc row, every",
            "// `interval` seconds, until `endurance` seconds after the last step. No guard holds it. shielded: kBurnRing and the",
            "// effect of the kBurnProof enemies keep it off; only such a blow falls on enemies at all.",
            "struct Burn { uint8_t material; bool shielded,undodged; uint8_t attribute; uint32_t attack; float fire,endurance,interval; };",
            "inline constexpr Burn kBurns[]={" + ",".join(
                f"{{{m},{str(bool(b['rings'])).lower()},{str(b['undodged']).lower()},{b['attribute']},{b['id']},{f(b['fire'])},{f(b['endurance'])},{f(b['interval'])}}}"
                for m, b in burns) + "};",
            f"constexpr uint32_t kBurnRing={rings.pop()[1]};",
            "inline constexpr uint32_t kBurnProof[]={" + ",".join(map(str, proof)) + "}; // NpcParam",
            "inline bool burns(unsigned material) {for(const auto& b:kBurns)if(b.material==material%100)return true;return false;}",
            "inline bool burnProof(uint32_t npc) {for(uint32_t id:kBurnProof)if(id==npc)return true;return false;}"]
    out += [f"inline constexpr float kHalfLife={f(d['half_life'])}; // maximum HP while cursed (SpEffect {HALF_LIFE}, flag 751)",
            "template<typename Row,unsigned N> inline const Row* find(const Row (&rows)[N],uint32_t id) {",
            "    unsigned lo=0,hi=N;",
            "    while(lo<hi) {const unsigned mid=(lo+hi)/2;if(rows[mid].id==id)return &rows[mid];if(rows[mid].id<id)lo=mid+1;else hi=mid;}",
            "    return nullptr;", "}",
            "// The build-up of an enemy's attack or bullet, nullptr without one.",
            "inline const Effect* ofAttack(uint32_t id) {const auto* c=find(kAttacks,id);return c?&kEffects[c->effect]:nullptr;}",
            "inline const Effect* ofBullet(uint32_t id) {const auto* c=find(kBullets,id);return c?&kEffects[c->effect]:nullptr;}",
            "inline const Blow* blow(uint32_t weapon_base) {return find(kBlows,weapon_base);}",
            "inline const Effect* effect(uint32_t id) {return find(kEffects,id);}",
            "} // namespace ds::gameplay::ailment_source", ""]
    return "\n".join(out)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--header", type=Path, required=True)
    parser.add_argument("--report", type=Path)
    a = parser.parse_args()
    data = extract(a.game_dir)
    a.header.write_text(header(data))
    if a.report:
        a.report.write_text(json.dumps(data, indent=1))
    print({k: len(data[k]) for k in ("effects", "attacks", "bullets", "weapons", "targets", "floors", "dry_rings", "armor", "guards")})
