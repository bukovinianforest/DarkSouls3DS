"""People of a map: the assembled humans (c0000) of the MSB and every character with a talk script, as rows of the map's
encounters.dse and one small model per human.

A human's NpcParam row has no health, defence or body: the game builds it from CharaInitParam like a player. Section HUMN
carries what that takes (attributes, level, humanity, weapons, armour, spells); the runtime computes the rest from the
rules and tables it already has for the player (combat/people_source.h). A model `n<entity>` holds the outfit, the face
(FaceGenParam), the hair, up to two right-hand weapons and a left-hand item, each weapon with its own display bit, and
only the clips the player's file has not: every shared one is a record with the flag ANIM_EXTERNAL that names a clip of
c0000.dsa. The runtime binds its keys from there.

Attack clips are those the human's battle goal asks for (NPC_ATK_* names in its compiled script). A kick or a left-hand
strike is a TAE307 body action in the source; the copy stores it as a plain attack event of the same judge, so the attack
driver of every other enemy plays it. Judges and weapon dummies of the second right-hand weapon and of the left hand are
moved by HAND_JUDGE, because the three weapons share the numbers.

On a map with a hand-written module only the people come this way, and enemies the module leaves out (RESIDENTS).

The helpers a white summon sign brings (map_events.summon_signs) are people too: hidden until their sign is used, and
their model is read only then. Left out, and counted in the report: invaders (not part of the port).
"""
from __future__ import annotations

import json
import re
import struct
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path
from types import SimpleNamespace

from .. import formats as F
from . import weapon_class_source as WC

HUMAN = "c0000"
HUMAN_RADIUS, HUMAN_HEIGHT = 0.35, 1.7      # the port's humanoid capsule: c0000's NpcParam body is zero
INVADERS = frozenset({6731, 6732, 6530, 6551, 6560, 6561, 6562, 6570})
FRIENDLY_TEAM = 2                            # ... of a character the player can talk to
HELPER_TEAM = 7                              # NpcParam.teamType of a summoned character
# Entity // 10 -> name shown while it speaks: NpcParam.nameId is 0 for nearly all of them.
NAMES = {600: "Solaire", 601: "Darkmoon Knightess", 602: "Oscar", 603: "Logan", 604: "Griggs", 605: "Dusk", 607: "Rhea",
         608: "Petrus", 609: "Vince", 610: "Nico", 613: "Laurentius", 616: "Eingyi", 617: "Quelana", 618: "Ingward",
         619: "Andre", 620: "Vamos", 621: "Giant Blacksmith", 622: "Rickert", 623: "Undead Merchant",
         624: "Undead Merchant", 625: "Merchant", 626: "Domhnall", 627: "Crestfallen Warrior", 628: "Siegmeyer",
         629: "Sieglinde", 630: "Lautrec", 631: "Shiva", 632: "Patches", 633: "Frampt", 634: "Kaathe", 637: "Oswald",
         638: "Alvina", 642: "Shiva's Guard", 651: "Black Iron Tarkus", 652: "Witch Beatrice", 653: "Maneater Mildred",
         654: "Solaire", 655: "Paladin Leeroy", 658: "Havel", 659: "Lautrec", 660: "Ricard", 670: "Dusk", 672: "Elizabeth", 673: "Gough",
         674: "Ciaran", 675: "Chester"}


@dataclass(frozen=True)
class Residents:
    """What of a map with a hand-written module comes from the game's data: its people, and the enemies the module leaves out."""
    apart: frozenset[int] = frozenset()      # people the module runs itself
    also: frozenset[int] = frozenset()       # characters who neither fight nor speak, but the people's events name them
    places: frozenset[int] = frozenset()     # talk ids spoken by a place, not by a body (c1000)
    without: frozenset[int] = frozenset()    # events that share flags with the people's and belong to the module
    foes: frozenset[int] = frozenset()       # enemies the module knows nothing of
    signs: frozenset[int] = frozenset()      # helpers whose white summon sign the script places
    story: frozenset[int] = frozenset()      # events of the map itself the module leaves to its script (firelink_story)
    props: frozenset[int] = frozenset()      # breakable objects these events watch; the map's own table of them has their row
    next_door: tuple = ()                    # (map, its events, its objects) that reach into this map: a lift between them


RESIDENTS = {
    "m10_01_00_00": Residents(apart=frozenset({6001}), places=frozenset({101648}),              # the Altar of Sunlight
                              # The Titanite Demon, the Channeler of the church and the crystal lizard; the six who climb
                              # over the parapets (11015250), the one who kicks the burning barrel down the stairs and the one
                              # behind the boxes (11015110).
                              foes=frozenset({1010340, 1010370, 1010400, 1010250, 1010251, *range(1010260, 1010264), 1010103,
                                              1010102}),
                              signs=frozenset({6540, 6590}),            # Solaire and Lautrec, at the Bell Gargoyles' fog
                              # ... the two walls of light that end at their first crossing, the church knight who is gone while Rhea prays there.
                              # The crystal lizard hides until its barrel is broken (11015130).
                              story=frozenset({11010120, 11015110, 11015130, 11010090, 11010150, 11010582}),
                              props=frozenset({1011103, 1011000})),
    "m10_02_00_00": Residents(also=frozenset({6060}), places=frozenset({102606}),                # the fire keeper
                              without=frozenset({11020800}),                            # the chest of lost key items
                              foes=frozenset({*range(1020200, 1020207), *range(1020209, 1020215)}),    # the graveyard's dead
                              # The basin gives way to Frampt after both bells, the pit under it, his way to the Altar; what is left
                              # of the fire keeper.
                              story=frozenset({11020350, 11020351, 11020352, 11026200, 11020105}),
                              next_door=("m16_00_00_00", frozenset({11600200}), frozenset({1601200}))),  # the lift of New Londo
}
PLACE_NAMES = {101648: "Altar of Sunlight", 102606: "Anastacia of Astora"}
ARMOR_SLOTS = ("equip_Helm", "equip_Armer", "equip_Gaunt", "equip_Leg")
SLOT_PREFIX = ("HD", "BD", "AM", "LG")
WEAPON_SLOTS = ("equip_Wep_Right", "equip_Subwep_Right", "equip_Wep_Left", "equip_Subwep_Left")
SPELL_SLOTS = tuple(f"equip_Spell_0{i}" for i in range(1, 6))
NPC_SPELL = 10000                            # Magic rows 13xxx-15xxx: the player's 3xxx-5xxx for the game's characters
STATS = ("baseVit", "baseWil", "baseEnd", "baseStr", "baseDex", "baseDurability", "baseMag", "baseFai")
HOLLOW_ARMOR = 2000000                       # protector ids of the hollowed outfits: the plain id above it
CATALYST, BOW = 8, 10                        # EquipParamWeapon.weaponCategory
HAND_BIT = (24, 25, 26)                      # display bits: right primary, right secondary, left
HAND_JUDGE = (0, 1000, 2000)                 # added to the judges and weapon dummies of the same three
KICK, LEFT = (3100, 4100), (5000, 5002, 5003)
LIGHT, HEAVY = (3000, 3001, 3002), (3300, 3301)
LIGHT_TWO, HEAVY_TWO = (4000, 4001, 4002), (4300, 4301)
CHANGE_WEAPON = (80, 81)                     # c0000 ESD machine 1 states 218, 217: right-hand weapon change, TAE33 swaps
RECEIVED = (9000, 2100, 9010)                # backstab, parry and riposte received (critical_attacks.py)
COMMON = (0, 1, 100, 110, 140, 141, 142, 200, 201, 202, 203, 500, 700, 701, 702, 703, 710, 711, 712, 713, 720, 721, 722,
          723, 730, 731, 732, 733, 2000, 6065, 30, 40, 86, 91, 695, 5, 104, 150, 151, 152)
TRIANGLES = 8000                             # as the smiths and merchants of the game (c2640: 8,394)


def base_id(ident: int) -> int:
    return ident - ident % 100


def name(entity: int) -> str:
    return NAMES.get(entity // 10, "")


def alias(entity: int) -> str:
    """Name of a human's model: at most seven letters, one per human of a map."""
    return f"n{entity % 1000000}"


def exclusion(p: dict, npc: dict, talks, signs=()) -> str | None:
    """Why a c0000 placement gets no row, or None."""
    if p["entity"] in INVADERS:
        return "invader (not part of the port)"
    if int(npc["teamType"]) == HELPER_TEAM and p["talk_id"] not in talks and p["entity"] not in signs:
        return "helper without a sign"
    return None if p["chara_init"] else "human without CharaInitParam"


def residents(game, map_id: str, placements: dict, npcs: dict, talks) -> set[int]:
    """Entities of the people a map with a hand-written module takes from the game's data; a zone of it has its own."""
    from .. import map_zones
    rule = RESIDENTS[map_id]
    zones = [z for z, zone in map_zones.ZONES.items() if zone.base == map_id]
    away = {int(c.entity_id) for z in zones for c in map_zones.layout(game, z)[0].characters} | rule.apart
    return rule.foes | rule.signs | {p["entity"] for p in placements.values() if p["entity"] in range(6000, 7000) and p["entity"] not in away and
            (p["entity"] in rule.also or p["talk_id"] in talks or
             p["model"] == "c0000" and exclusion(p, npcs[p["npc_param"]], talks) is None)}


def battle_goals(src, map_id: str) -> list:
    from soulstruct.containers import Binder
    rel = f"script/{map_id}.luabnd.dcx"
    return Binder.from_path(src.path(rel)).entries if (src.root / rel).is_file() else []


def goal_requests(binder_entries, goal: int) -> set[str]:
    """NPC_ATK_* names of a battle goal's compiled script, with those of the shared functions it calls."""
    entry = next((e for e in binder_entries if (m := re.fullmatch(r"(\d+)_battle\.lua", e.name.replace("\\", "/").rsplit("/", 1)[-1]))
                  and int(m[1]) == goal), None)
    if entry is None:
        return set()
    text = bytes(entry.data)
    found = {m.decode() for m in re.findall(rb"NPC_ATK_\w+", text)}
    for call, request in (("NPC_RYOUTE_Switch", "SwitchWep"), ("CommonNPC_SwitchBothHandMode", "SwitchWep"),
                          ("CommonNPC_ChangeWepR1", "ChangeWep_R1"), ("CommonNPC_ChangeWepR2", "ChangeWep_R2")):
        if call.encode() in text:
            found.add("NPC_ATK_" + request)
    return found


@lru_cache(maxsize=1)
def motion_table() -> dict[int, dict[int, int]]:
    """Weapon base id -> logical clip -> the clip the player's attack rows play (equipment_source_tables.h)."""
    root = Path(__file__).resolve().parents[4]
    data = json.loads((root / "data/gameplay/asylum/melee_equipment.json").read_text())
    rows: dict[int, dict[int, int]] = {}
    for r in data["player_motions"]:
        if r["hit"] == 0:
            rows.setdefault(r["weapon"], {})[r["logical_clip"]] = r["clip"]
    return {e["id"]: rows.get(e["motion_set"], {}) for e in data["equipment"]}


def cast_clips(tables: dict, spells) -> list[int]:
    from .player_magic import CAST_CLIPS, cast_clip
    rows = (tables["Magic"].rows.get(s) for s in spells if s > 0)
    return sorted({cast_clip(int(r["refType"]), 1) for r in rows if r and int(r["refType"]) in CAST_CLIPS})


def plain_spell(tables: dict, ident: int) -> int:
    """The player's row of a spell: the characters' copies start the same bullet or effect."""
    rows = tables["Magic"].rows
    own, plain = rows.get(ident), rows.get(ident - NPC_SPELL)
    if not own or ident < NPC_SPELL:
        return ident
    if not plain or any(int(own[k]) != int(plain[k]) for k in ("refType", "refCategory", "refId")):
        raise ValueError(f"Magic {ident} is no copy of {ident - NPC_SPELL}")
    return ident - NPC_SPELL


def human(tables: dict, init_id: int, npc: dict, requests: set[str]) -> dict:
    """What a human carries and can do: the HUMN row's fields and the attack clips per hand."""
    init = tables["CharaInitParam"].rows[init_id]
    weapons = [max(0, int(init[k])) for k in WEAPON_SLOTS]
    armor = [max(0, int(init[k])) for k in ARMOR_SLOTS]
    spells = [plain_spell(tables, max(0, int(init[k]))) for k in SPELL_SLOTS]
    rows, motions = tables["EquipParamWeapon"].rows, motion_table()
    category = [int(rows[base_id(w)]["weaponCategory"]) if w else -1 for w in weapons]
    clips, wants = {}, lambda token: "NPC_ATK_" + token in requests
    for hand in (0, 1):
        if not weapons[hand] or category[hand] in (CATALYST, BOW):
            continue
        logical = [*(LIGHT if wants("NormalR") else ()), *(HEAVY if wants("LargeR") else ()), *(KICK[:1] if wants("PushR") else ())]
        if wants("SwitchWep"):
            logical += [*LIGHT_TWO, *HEAVY_TWO, *(KICK[1:] if wants("PushR") else ())]
        known = motions.get(base_id(weapons[hand]), {})
        clips[hand] = list(dict.fromkeys(known[c] for c in logical if c in known))
    if weapons[2] and wants("NormalL"):
        known = motions.get(base_id(weapons[2]), {})
        clips[2] = list(dict.fromkeys(known[c] for c in LEFT if c in known))
    effects = tables["SpEffectParam"].rows
    regen = sum(float(effects[e]["staminaRecoverChangeSpeed"]) for k in range(8) if (e := int(npc[f"spEffectID{k}"])) in effects)
    casts = cast_clips(tables, spells) if wants("MagicR") and CATALYST in category[:2] else []
    return dict(init=init_id, stats=[int(init[k]) for k in STATS], level=int(init["soulLv"]), humanity=int(init["baseLuc"]),
                regen=regen, weapons=weapons, armor=armor, spells=spells, hands=clips, casts=casts,
                change=[*CHANGE_WEAPON] if weapons[0] and weapons[1] else [])


def display_mask(h: dict) -> int:
    """What an instance shows at first: the first right-hand weapon and the left hand's."""
    return sum(1 << HAND_BIT[hand] for hand in (0, 2) if h["weapons"][hand])


def pack_human(key: int, h: dict) -> bytes:
    plain = [a - HOLLOW_ARMOR if a >= HOLLOW_ARMOR else a for a in h["armor"]]
    return F.ENCOUNTER_HUMAN.pack(key, *h["stats"], h["level"], h["humanity"], 0, h["regen"], *h["weapons"], *plain,
                                  *h["spells"])


# --- models -------------------------------------------------------------------------------------------------------------

class Source:
    """The binders every human shares, read once."""

    def __init__(self, src, tables: dict):
        from soulstruct.containers import Binder
        from .. import player as P
        from ..weapon_packs import PACK_ANIBNDS
        self.src, self.tables, self.root = src, tables, src.root
        body = Binder.from_path(src.path(f"chr/{HUMAN}.chrbnd.dcx"))
        self.flver = bytes(next(e for e in body.entries if e.name.lower().endswith(".flver")).data)
        self.tpfs = self._tpfs(body) + P.shared_body_tpfs(self.root)
        entries, known = [], set()
        for file in (*P.PLAYER_ANIBNDS, *PACK_ANIBNDS):
            if (self.root / "chr" / file).exists():
                for e in Binder.from_path(src.path("chr/" + file)).entries:
                    key = e.name.replace("\\", "/").rsplit("/", 1)[-1].lower()
                    if key not in known or not key.endswith((".hkx", ".tae")):
                        entries.append(e)
                    known.add(key)
        self.anibnd = SimpleNamespace(entries=entries)

    @staticmethod
    def _tpfs(binder) -> list:
        from soulstruct.containers import TPF
        return [TPF.from_bytes(e.data) for e in binder.entries if e.name.lower().endswith(".tpf")]

    def exists(self, part: str) -> bool:
        return (self.root / "parts" / f"{part}.partsbnd.dcx").exists()

    def part(self, part: str) -> tuple[bytes, list]:
        from soulstruct.containers import Binder
        binder = Binder.from_path(self.src.path(f"parts/{part}.partsbnd.dcx"))
        flvers = [e for e in binder.entries if e.name.lower().endswith(".flver")]
        own = next((e for e in flvers if e.name.replace("\\", "/").rsplit("/", 1)[-1].lower() == f"{part.lower()}.flver"), flvers[0])
        return bytes(own.data), self._tpfs(binder)


def body_parts(source: Source, init: dict) -> tuple[list[str], set[int], dict, list[str]]:
    """Part names of the outfit over the body, the mesh flags it hides, the hair (npc_appearance) and notes."""
    from ..npc_appearance import hair_part
    sex, hollow = "M" if int(init["npcPlayerSex"]) else "F", int(init["npcPlayerDrawType"]) == 4
    suffixes, notes, names, hidden = (("_M", "") if hollow else ("",)), [], [], set()

    def pick(prefix: str, model: int) -> str | None:
        return next((n for s in suffixes for g in ("A", sex, "M") if source.exists(n := f"{prefix}_{g}_{model:04d}{s}")), None)
    names += [n for n in (pick("FC", 0), pick("FG", 0)) if n]
    face = source.tables["FaceGenParam"].rows.get(int(init["npcPlayerFaceGenId"]))
    hair = None
    if face is None:
        notes.append(f"no FaceGenParam {init['npcPlayerFaceGenId']}: the mean face, no hair")
    else:
        try:
            hair = hair_part(source.tables, init, source.root / "parts", sex=sex, hollow=hollow)
            names.append(hair["part"])
        except ValueError as error:
            notes.append(str(error))
    rows = source.tables["EquipParamProtector"].rows
    for slot, prefix in zip(ARMOR_SLOTS, SLOT_PREFIX):
        ident = int(init[slot])
        row = rows.get(base_id(ident)) if ident > 0 else None
        part = pick(prefix, int(row["equipModelId"]) if row else 0)
        if part is None:
            notes.append(f"{slot} {ident}: no part")
            continue
        names.append(part)
        if row:
            hidden |= {k for k in range(48) if int(row.get(f"invisibleFlag{k:02d}", 0))}
    return names, hidden, hair, notes


def held_items(source: Source, h: dict) -> list[dict]:
    """The drawn weapons: hand index, part, bone, rotation."""
    from .. import player as P
    rows, out, seen = source.tables["EquipParamWeapon"].rows, [], set()
    for hand, weapon in enumerate(h["weapons"][:3]):
        if not weapon:
            continue
        row = rows[base_id(weapon)]
        part = f"WP_A_{int(row['equipModelId']):04d}"
        if not source.exists(part):
            raise ValueError(f"weapon {weapon}: no {part}")
        bone = "L_Weapon" if hand == 2 or int(row["weaponCategory"]) == BOW else "R_Weapon"
        label = part if part not in seen else f"{part}_{hand}"      # the same model in both hands
        seen.add(label)
        rotation = P.held_part_rotations([(label, bone)], [dict(part=label, weapon=weapon)], rows).get(label)
        out.append(dict(hand=hand, weapon=weapon, part=part, label=label, bone=bone, rotation=rotation,
                        variation=int(row["behaviorVariationId"])))
    return out


def combat(source: Source, h: dict, held: list[dict], events: dict[int, list]) -> tuple[dict, dict[int, int]]:
    """convert_character's combat argument for the strikes of every hand, and clip -> judge shift."""
    behavior, attack = source.tables["BehaviorParam_PC"].rows, source.tables["AtkParam_Pc"].rows
    rows, hits, shift, main = {}, {}, {}, held[0]["variation"] if held else 0
    for item in held:
        hand, by_judge = item["hand"], {}
        for rid, r in behavior.items():
            if int(r["variationId"]) == item["variation"]:
                by_judge[int(r["behaviorJudgeId"])] = (rid, r)
        for clip in h["hands"].get(hand, ()):
            shift[clip] = HAND_JUDGE[hand]
            for judge in sorted(strikes(events[clip])):
                if judge not in by_judge:
                    raise ValueError(f"clip {clip}: variation {item['variation']} has no judge {judge}")
                rid, r = by_judge[judge]
                if int(r["refType"]) != 0:
                    raise ValueError(f"clip {clip}: judge {judge} is no attack")
                rows[rid * 10 + hand] = dict(r, variationId=main, behaviorJudgeId=judge + HAND_JUDGE[hand],
                                             refId=int(r["refId"]))
                a = dict(attack[int(r["refId"])])
                if int(a["hitSourceType"]) == 0:              # on the weapon; 1: on the body
                    for i in range(4):
                        for k in (1, 2):
                            if int(a[f"hit{i}_DmyPoly{k}"]) >= 0:
                                a[f"hit{i}_DmyPoly{k}"] += HAND_JUDGE[hand]
                if hits.setdefault(int(r["refId"]), a) != a:
                    raise ValueError(f"AtkParam_Pc {r['refId']} belongs to two hands")
    return dict(behavior_variation=main, behavior_rows=rows, atk_rows=hits, export_ragdoll=False, skip_missing_points=True,
                dummy_parts=[(item["label"], HAND_JUDGE[item["hand"]]) for item in held], body_dummies=True,
                extra_dummy_refs=cast_points(source, h, held, events)), shift


def cast_points(source: Source, h: dict, held: list[dict], events: dict[int, list]) -> set[int]:
    """Where the spells leave (TAE64), of the catalyst or the body. A point without a bone stays out: the runtime then
    casts from the chest, as for the player."""
    from soulstruct.flver import FLVER
    wanted = {struct.unpack_from("<i", e.params)[0] for c in h["casts"] for e in events[c] if e.type == 64}
    if not wanted:
        return set()
    rows = source.tables["EquipParamWeapon"].rows
    hand = next(i["hand"] for i in held if int(rows[base_id(i["weapon"])]["weaponCategory"]) == CATALYST)
    body = {d.reference_id for d in FLVER.from_bytes(source.flver).dummies if d.attach_bone_index >= 0}
    weapon = {d.reference_id for d in FLVER.from_bytes(source.part(held[[i["hand"] for i in held].index(hand)]["part"])[0]).dummies}
    return {r + HAND_JUDGE[hand] for r in wanted & weapon} | wanted & body - weapon


def strikes(events: list) -> set[int]:
    """Judges of a clip's strikes (animation_patch.strike_judge)."""
    from ..animation_patch import strike_judge
    plain = any(e.type == 1 for e in events)
    return {j for e in events if (j := strike_judge(e.type, e.params, plain)) is not None}


def convert(source: Source, a: dict, out_dir: Path, textures, donor: bytes, extra_clips=()) -> dict:
    """Write out_dir/<model>.dsa for one row of the roster."""
    from .. import character as C, facegen, npc_appearance as NA, player as P
    from ..animation_patch import add_external, strike_events
    from ..model_reduction import Reduction
    from ..profiles import PROFILES
    from ..validate import validate_character_bytes
    from ..weapon_packs import check_pack_skeleton, clip_sources
    h, model = a["human"], a["model"]
    init = source.tables["CharaInitParam"].rows[h["init"]]
    names, hidden, hair, notes = body_parts(source, init)
    held, parts, tpfs = held_items(source, h), [], list(source.tpfs)
    for n in names:
        data, more = source.part(n)
        parts.append((n, data, None))
        tpfs += more
    for item in held:
        data, more = source.part(item["part"])
        parts.append((item["label"], data, item["bone"]))
        tpfs += more
    binders = SimpleNamespace(anibnd=source.anibnd, flver=source.flver, tpfs=tpfs, parts=parts, game_root=source.root)
    binders.part_local_rotations = {i["label"]: i["rotation"] for i in held if i["rotation"] is not None}
    binders.part_display_bits = {i["label"]: HAND_BIT[i["hand"]] for i in held}
    if hair:
        NA.bind_hair_colour(binders, hair)
        facegen.bind_preset(binders, source.root, source.tables, int(init["npcPlayerFaceGenId"]), any_row=True)
    available = {C._anim_id(e.name.replace("\\", "/").rsplit("/", 1)[-1]) for e in source.anibnd.entries if e.name.lower().endswith(".hkx")}
    attacks = [c for hand in sorted(h["hands"]) for c in h["hands"][hand]]
    wanted = list(dict.fromkeys([a["idle_clip"], *COMMON, *RECEIVED, *h["change"], *h["casts"], *a["event_clips"], *extra_clips, *attacks]))
    motion, events_of = clip_sources(source.anibnd.entries, [c for c in wanted if c // 10000 in groups(source)])
    lost = [c for c in wanted if motion.get(c) not in available]
    if set(lost) & {*attacks, *h["casts"], *COMMON}:
        raise ValueError(f"{model}: clips without a motion {lost}")
    shared = shared_clips(donor)
    external = [c for c in wanted if c in shared and c not in attacks]
    own = [c for c in wanted if c not in external and c not in lost]
    binders.animation_sources, binders.event_sources = motion, events_of
    events = {c: clip_events(source, events_of.get(c, c)) for c in (*attacks, *h["casts"])}
    fight, shift = combat(source, h, held, events)
    instance = (a["part"], a["position"], a["yaw"], tuple(a["draw_groups"]), a["entity"], a["mask"])
    fit = Reduction(triangles=TRIANGLES)
    result = C.convert_character(None, model, [instance], out_dir, textures, PROFILES["low"], tuple(own), binders=binders,
                                 hidden_parts=hidden, min_texture_px=P.PLAYER_MIN_TEXTURE_PX, combat=fight if held else None,
                                 skin_filter=fit.meshes_only)
    path = out_dir / f"{model}.dsa"
    data = path.read_bytes()
    check_pack_skeleton(data, donor)
    data = strike_events(data, shift)
    data = add_external(data, donor, external)
    path.write_bytes(data)
    check = validate_character_bytes(data, out_dir)
    return dict(bytes=len(data), own=len(own), external=len(external), missing_clips=lost, parts=names, notes=notes,
                weapons=[i["weapon"] for i in held], errors=check["errors"], triangles=fit.report["triangles"], stats=result.stats)


@lru_cache(maxsize=2)
def _shared_clips(donor: bytes) -> frozenset[int]:
    return frozenset(a[0] for a in F.read_character(donor).section("ANIM", F.CHAR_ANIM))


def shared_clips(donor: bytes) -> frozenset[int]:
    return _shared_clips(donor)


def groups(source: Source) -> set[int]:
    return {int(m[1]) for e in source.anibnd.entries
            if (m := re.fullmatch(r"a(\d+)\.tae", e.name.replace("\\", "/").rsplit("/", 1)[-1].lower()))}


def clip_events(source: Source, clip: int) -> list:
    from ..character import parse_tae_ds1
    cache = source.__dict__.setdefault("_taes", {})
    group = clip // 10000
    if group not in cache:
        entry = next(e for e in source.anibnd.entries
                     if e.name.replace("\\", "/").rsplit("/", 1)[-1].lower() == f"a{group:02d}.tae")
        cache[group] = parse_tae_ds1(bytes(entry.data))
    return cache[group].get(clip % 10000, [])
