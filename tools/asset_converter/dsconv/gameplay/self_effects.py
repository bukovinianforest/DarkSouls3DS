"""What a used item or a cast spell does to the player: the SpEffectParam rows behind EquipParamGoods and Magic.

A source reaches its effects directly (refCategory 2) or through a chain of 0.03 s bullets whose
spEffectIDForShooter is the effect (refCategory 1); an area heal gives its caster that one too.
One row per source merges that chain: HP per application, timed rates, the ailments it clears.
Timed rows are spCategory 10001 and refuse another use while one is active (useLimitCategory 2); Cast Light's is
category 20 and stands beside them (useLimitCategory 0), and so does Magic Shield's 10006 on the left-hand shield
(useLimitCategory 13). effectEndurance -1 runs until a rule of the runtime ends it.

Not carried over: the parasite egg of stateInfo 198 and the ghost contact of stateInfo 157 have no receiver yet (the
state id stays in the row); Iron Flesh's damage levels (1150) and defFlickPower; what a miracle does to allies.
"""
from __future__ import annotations

import struct
from pathlib import Path

from ..character import parse_tae_ds1
from ..gameparam import scan_gameparam

# Goods with an effect on the user: Elizabeth's Mushroom, Divine Blessing, Green Blossom, Bloodred Moss, Blooming
# Purple Moss, Purging Stone, Egg Vermifuge, Transient Curse. Purple Moss, resins, souls and Humanity
# have their own tables.
GOODS = (230, 240, 260, 270, 272, 274, 275, 312)
# EquipParamGoods.goodsUseAnim -> c0000 clip (ESD machine 1), its TAE65 at DummyPoly 1
USE_CLIPS = {0: 7500, 6: 7570}
POISON, TOXIC, BLEED, CURSE = 1, 2, 4, 8
CLEARS = {"poizonAttackPower": POISON, "registIllness": TOXIC, "registBlood": BLEED, "registCurse": CURSE}
# spCategory of a timed effect -> the place it takes in the runtime (PlayerEffects): the one buff, or the light.
CATEGORY_SLOTS = {10001: 0, 20: 1, 10006: 2}
# SpEffectParam.moveType: movement class 5, MoveParam rows without run and dash, and 7, the rows 60 to 76 of a body of iron,
# which are the overloaded one's whatever the load (native 0x403710).
WALK_ONLY, IRON = 3, 5
# The second and third effects of a spell that only accompany the first: Iron Flesh's feet and damage levels, the sign over
# the caster of Vow of Silence.
COMPANIONS = {1140: 1130, 1150: 1130, 611: 610}


def effect_chain(tables, category: int, ref: int) -> list[int]:
    """SpEffectParam ids a Goods/Magic reference puts on its user, in order."""
    if category == 2:
        return [ref]
    if category != 1:
        raise ValueError(f"reference category {category} has no effect chain")
    out, seen = [], set()
    while ref >= 0:
        if ref in seen:
            raise ValueError(f"cyclic bullet chain at {ref}")
        seen.add(ref)
        b = tables["Bullet"].rows[ref]
        if b["FollowType"] == 2 and b["isHitBothTeam"]:
            break       # an area that goes with its caster, for whoever stands in it (aura)
        if b["atkId_Bullet"] or b["numShoot"] != 1 or b["initVellocity"]:
            raise ValueError(f"bullet {ref} does more than carry an effect")
        if b["spEffectIDForShooter"] > 0:       # spEffectId0 is for the allies the bullet touches
            out.append(b["spEffectIDForShooter"])
        ref = b["HitBulletID"]
    return out


def aura(tables, category: int, ref: int) -> float:
    """Radius of the area a Magic reference leaves around its caster for as long as the effect lasts; 0: none."""
    while category == 1 and ref >= 0:
        b = tables["Bullet"].rows[ref]
        if b["FollowType"] == 2 and b["isHitBothTeam"]:
            return float(b["hitRadius"])
        ref = b["HitBulletID"]
    return 0.0


def merge(tables, source: int, ids: list[int]) -> dict:
    row = dict(source=source, effect=0, duration=0.0, interval=0.0, hp=0, hp_rate=0.0, attack=1.0,
               cut=[1.0, 1.0, 1.0, 1.0], stamina=0.0, state=0, cures=0, adjust=False, sight=0, hearing=0, walk=False, slot=0, iron=False,
               mend=0, stability=1.0, area=0.0)
    for ident in ids:
        e = tables["SpEffectParam"].rows[ident]
        if ident in COMPANIONS:
            if (row["effect"], row["duration"]) != (COMPANIONS[ident], e["effectEndurance"]) or e["moveType"] not in (0, IRON):
                raise ValueError(f"effect {ident} no longer goes with {COMPANIONS[ident]}")
            row["iron"] |= e["moveType"] == IRON
            continue
        physical = {e[f"{c}DamageCutRate"] for c in ("neutral", "slash", "blow", "thrust")}
        if len(physical) != 1:
            raise ValueError(f"effect {ident}: damage cut differs between physical attributes")
        rates = [physical.pop()] + [e[f"{c}DamageCutRate"] for c in ("magic", "fire", "thunder")]
        attack = {e[f"{c}AttackRate"] for c in ("physics", "magic", "fire", "thunder")}
        if len(attack) != 1:
            raise ValueError(f"effect {ident}: attack rate differs between channels")
        acts = e["changeHpPoint"] or e["changeHpRate"] or min(rates) != 1 or attack != {1}
        for field, bit in CLEARS.items():
            if e[field] == -99999:
                row["cures"] |= bit
            elif e[field]:
                raise ValueError(f"effect {ident}: builds up {field}")
        if e["moveType"] not in (0, WALK_ONLY):
            raise ValueError(f"effect {ident}: unreviewed moveType {e['moveType']}")
        if row["effect"] and e["moveType"] and not acts and (e["stateInfo"], e["effectEndurance"]) == (row["state"], row["duration"]):
            row["walk"] = True      # Chameleon's second effect: the same state and end, it only slows the feet
            continue
        if e["insideDurability"] and not e["effectEndurance"]:
            row["mend"] = -e["insideDurability"]
        if not (acts or e["effectEndurance"]):
            continue
        if row["effect"]:
            raise ValueError(f"source {source}: two acting effects {row['effect']}, {ident}")
        if e["effectEndurance"] and e["spCategory"] not in CATEGORY_SLOTS:
            raise ValueError(f"effect {ident}: timed outside categories {tuple(CATEGORY_SLOTS)}")
        row.update(sight=e["sightSearchEnemyCut"], hearing=e["hearingSearchEnemyCut"], walk=e["moveType"] == WALK_ONLY,
                   slot=CATEGORY_SLOTS.get(e["spCategory"], 0),
                   effect=ident, duration=e["effectEndurance"], interval=e["motionInterval"],
                   hp=-e["changeHpPoint"], hp_rate=-e["changeHpRate"], attack=attack.pop(), cut=rates,
                   stamina=float(e["staminaRecoverChangeSpeed"]), state=e["stateInfo"], stability=float(e["guardStaminaCutRate"]),
                   adjust=bool(e["bAdjustMagicAblity"] and e["bAdjustFaithAblity"]))
    if not row["effect"]:       # only clears an ailment
        row["effect"] = ids[-1]
        row["state"] = tables["SpEffectParam"].rows[ids[-1]]["stateInfo"]
    return row


def extract(game: Path) -> dict:
    from soulstruct.containers import Binder
    from .player_magic import SELF_SPELLS
    tables, _ = scan_gameparam(game)
    tae = next(e for e in Binder.from_path(game / "chr/c0000.anibnd.dcx").entries
               if e.name.replace("\\", "/").endswith("/a00.tae"))
    taes = parse_tae_ds1(tae.data)
    effects, goods = [], []
    for ident in GOODS:
        g = tables["EquipParamGoods"].rows[ident]
        if not g["isConsume"] or g["goodsUseAnim"] not in USE_CLIPS:
            raise ValueError(f"goods {ident}: unreviewed use")
        row = merge(tables, ident, effect_chain(tables, g["refCategory"], g["refId"]))
        if bool(row["duration"]) != (g["useLimitCategory"] == 2):
            raise ValueError(f"goods {ident}: use limit does not match its duration")
        clip = USE_CLIPS[g["goodsUseAnim"]]
        cues = [e.start for e in taes[clip] if e.type == 65 and struct.unpack_from("<i", e.params)[0] == 1]
        if len(cues) != 1:
            raise ValueError(f"clip {clip}: {len(cues)} item cues at dummy 1")
        effects.append(row)
        goods.append(dict(goods=ident, clip=clip, commit=cues[0]))
    for ident in SELF_SPELLS:
        m = tables["Magic"].rows[ident]
        effects.append(dict(merge(tables, ident, effect_chain(tables, m["refCategory"], m["refId"])), area=aura(tables, m["refCategory"], m["refId"])))
    return dict(effects=effects, goods=goods)


def header(data: dict) -> str:
    from .player_magic import _f
    out = ["// Generated from local DSR by dsconv.gameplay.self_effects.", "#pragma once", "#include <cstdint>",
           "namespace ds::gameplay::effect_source {",
           "enum Cure : uint8_t { kCurePoison=1, kCureToxic=2, kCureBleed=4, kCureCurse=8 };",
           "// SpEffectParam of a used good or a cast spell on its user. source: goods id (a spell's Magic id is its goods id).",
           "// duration 0: one application. hp / hp_rate: HP and percent of maximum HP per application, + heals; timed rows",
           "// apply them every interval. attack: rate on every channel; cut: damage rate of physical, magic, fire, lightning.",
           "// stamina: added recovery per second. state: SpEffectParam.stateInfo. adjust: hp grows with the catalyst.",
           "// duration < 0: until the runtime ends it. sight, hearing: percent taken from every enemy's eye distance and from",
           "// every noise. walk: no run, dash or jump; iron: the feet of an overloaded one, no jump. slot: 0 the one buff",
           "// (spCategory 10001), 1 the light (20), 2 the left-hand shield (10006), whose own magic cut and stability it changes.",
           "// mend: durability given back to everything worn. area: metres around the caster in which others are under it too.",
           "struct Effect {", "    uint32_t source,effect; float duration,interval; int32_t hp; float hp_rate,attack,cut[4],stamina;",
           "    uint16_t state; uint8_t cures; bool adjust; uint8_t sight,hearing; bool walk; uint8_t slot; bool iron;",
           "    uint16_t mend; float stability,area;", "};",
           "enum State : uint16_t { kStateUnseen=8, kStateSilence=24, kStateFeather=47, kStateDisguise=95, kStateLight=147, kStateShield=158, kStateRetort=170 };", "inline constexpr Effect kEffects[]={"]
    for r in data["effects"]:
        out.append("    {" + ",".join([str(r["source"]), str(r["effect"]), _f(r["duration"]), _f(r["interval"]), str(r["hp"]),
                   _f(r["hp_rate"]), _f(r["attack"]), "{" + ",".join(map(_f, r["cut"])) + "}", _f(r["stamina"]),
                   str(r["state"]), str(r["cures"]), "true" if r["adjust"] else "false", str(r["sight"]), str(r["hearing"]),
                   "true" if r["walk"] else "false", str(r["slot"]), "true" if r["iron"] else "false", str(r["mend"]), _f(r["stability"]),
                   _f(r["area"])]) + "},")
    out += ["};", "inline const Effect* effect(uint32_t source) { for(const auto& e:kEffects)if(e.source==source)return &e;return nullptr; }",
            "// goodsUseAnim clip of c0000 and its TAE65 item cue.",
            "struct Goods { uint32_t goods,clip; float commit; };", "inline constexpr Goods kGoods[]={"]
    out += [f"    {{{g['goods']},{g['clip']},{_f(g['commit'])}}}," for g in data["goods"]]
    out += ["};", "inline const Goods* goods(uint32_t id) { for(const auto& g:kGoods)if(g.goods==id)return &g;return nullptr; }",
            "} // namespace ds::gameplay::effect_source", ""]
    return "\n".join(out)
