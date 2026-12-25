"""Source snapshot for the Knight, Hollow arrow and supported Asylum resource consumables.

python -m dsconv.gameplay.player_resources --game-dir /path/to/DSR
"""
from pathlib import Path
import argparse
import ast
import json
import struct

from .sources import Sources, fmg_tables
from ..gameparam import scan_gameparam, load_paramdefs
from ..character import parse_tae_ds1


# Hidden in the MSB until a flag brings them, by part: the Peculiar Doll in the first cell on the second visit (EMEVD 11810350).
LATER_TREASURES = {1811650: 11810000}

def roll_resources(esp: ast.Module, move: dict) -> dict:
    """Verified c0000 roll admission/cost; native stamina clamping is separate."""
    states = {node.name: node for node in esp.body if isinstance(node, ast.ClassDef)}
    costs = []
    # Source MoveParam query order is F/B/L/R. State34 uses slot3 (right).
    state_ids = (32, 33, 35, 34)
    for slot, state in enumerate(state_ids):
        enter = next(node for node in states[f'State_{state}'].body
                     if isinstance(node, ast.FunctionDef) and node.name == 'enter')
        calls = [node for node in ast.walk(enter) if isinstance(node, ast.Call) and isinstance(node.func, ast.Name)]
        motion = next(node for node in calls if node.func.id == 'ChangeGeneralAnimCategorized')
        animation = next(arg.value for arg in motion.keywords if arg.arg == 'anim_id')
        if (not isinstance(animation, ast.Call) or not isinstance(animation.func, ast.Name) or
            animation.func.id != 'GetAnimIDFromMoveParam' or ast.literal_eval(animation.args[0]) != slot):
            raise ValueError('source roll MoveParam mapping changed')
        cost = next(node for node in calls if node.func.id == 'AddStamina')
        costs.append(-ast.literal_eval(cost.keywords[0].value))
        admitted = False
        for branch in ast.walk(states['State_0']):
            if not isinstance(branch, ast.If) or not any(isinstance(node, ast.Return) and
                isinstance(node.value, ast.Name) and node.value.id == f'State_{state}' for node in branch.body):
                continue
            admitted |= any(isinstance(test, ast.Compare) and isinstance(test.left, ast.Call) and
                isinstance(test.left.func, ast.Name) and test.left.func.id == 'GetStamina' and
                len(test.ops) == 1 and isinstance(test.ops[0], ast.Gt) and
                len(test.comparators) == 1 and ast.literal_eval(test.comparators[0]) == 10
                for test in ast.walk(branch.test))
        if not admitted:
            raise ValueError('source roll admission is no longer GetStamina() > 10')
    clips = [move[key] for key in ('escapeF', 'escapeB', 'escapeL', 'escapeR')]
    if costs != [30] * 4 or clips != [700, 701, 702, 703]:
        raise ValueError('supported original roll cost/clips changed')
    return {'esd_machine': 1, 'states': list(state_ids), 'move_param': 0, 'clips': clips,
            'cost': costs[0], 'minimum_stamina': 10, 'minimum_exclusive': True}


def extract(game: Path) -> dict:
    from soulstruct.containers import Binder
    src = Sources.open(game)
    for name in ("param/GameParam/GameParam.parambnd.dcx", "paramdef/paramdef.paramdefbnd.dcx"):
        src.path(name)
    tables, _ = scan_gameparam(src.root)
    names, _ = fmg_tables(src)
    initial = tables["CharaInitParam"].rows[3001]
    slots = {key: initial[key] for key in ("equip_Wep_Right", "equip_Wep_Left", "equip_Helm", "equip_Armer",
                                          "equip_Gaunt", "equip_Leg")}
    weapons = {}
    for key in ("equip_Wep_Right", "equip_Wep_Left"):
        wid = slots[key]
        row = tables["EquipParamWeapon"].rows[wid]
        weapons[str(wid)] = {k: row[k] for k in ("equipModelId", "attackBasePhysics", "physGuardCutRate",
                                                "staminaGuardDef", "wepmotionCategory", "enableGuard")}
        weapons[str(wid)]["name"] = names["Weapon_name"][wid]
    events = {}
    bnd = Binder.from_path(src.path("chr/c2500.anibnd.dcx"))
    for entry in bnd.entries:
        if entry.name.endswith(".tae"):
            for clip, evs in parse_tae_ds1(entry.data).items():
                if clip in (23000, 23001):
                    events[str(clip)] = [{"time": e.start, "end": e.end, "parameters": list(struct.unpack("<4i", e.params))}
                                         for e in evs if e.type == 2]
    behavior = tables["BehaviorParam"].rows[225000300]
    assert behavior["variationId"] == 25000 and behavior["behaviorJudgeId"] == 300 and behavior["refType"] == 1
    bullet = tables["Bullet"].rows[behavior["refId"]]
    if bullet["isPenetrate"] or bullet["isPenetrateMap"]:
        raise ValueError("supported Hollow arrow must be non-penetrating against bodies and map")
    atk = tables["AtkParam_Npc"].rows[bullet["atkId_Bullet"]]
    # Soul/Humanity items share this source item type and existing animation clock.
    # Reuse Soulstruct's existing CHR ESD decoder; do not infer clip IDs from goodsUseAnim.
    from soulstruct.darksouls1r.ezstate.esd import ChrESD
    esd = ChrESD.from_path(src.path("chr/c0000.esd.dcx"))
    # Soulstruct stores mutable command arguments, but its EZL decoder uses slices as
    # dictionary keys. Normalize this decoded copy to bytes; no dependency mutation.
    def immutable_commands(commands):
        for command in commands:
            command.args = [bytes(arg) for arg in command.args]
    def immutable_condition(condition):
        immutable_commands(condition.pass_commands)
        for child in condition.subconditions:
            immutable_condition(child)
    for machine in (0,1):
        for state in esd.state_machines[machine].values():
            immutable_commands(state.enter_commands + state.exit_commands + state.ongoing_commands)
            for condition in state.conditions:
                immutable_condition(condition)
    esp = ast.parse(esd.to_esp(1))
    # State.to_esp comments everything following a test=True node, even when
    # next_state=-1 and its conditional children can fall through. Inspect the
    # actual conditions for signed stamina; do not modify the dependency.
    from soulstruct.base.ezstate.esd.ezl_parser import decompile
    from soulstruct.base.ezstate.esd.esd_type import ESDType
    negative_states=[]
    for state_id,state in esd.state_machines[0].items():
        pending=list(state.conditions)
        while pending:
            condition=pending.pop();pending.extend(condition.subconditions)
            raw=bytes(condition.test_ezl)
            if b'\x82\xe9\x03\x00\x00' not in raw:continue # test chr[1001], GetStamina
            expression=ast.parse(decompile(raw,ESDType.CHR),mode='eval')
            if any(isinstance(test,ast.Compare) and isinstance(test.left,ast.Call) and
                   isinstance(test.left.func,ast.Name) and test.left.func.id=='GetStamina' and
                   len(test.ops)==1 and isinstance(test.ops[0],ast.Lt) and
                   len(test.comparators)==1 and isinstance(test.comparators[0],ast.Constant) and
                   test.comparators[0].value==0 for test in ast.walk(expression)):
                negative_states.append(state_id);break
    negative_states.sort()
    if not negative_states:raise ValueError('original ESD no longer recognizes signed stamina')
    def item_type_nine(node):
        return any(isinstance(n, ast.Compare) and isinstance(n.left, ast.Call) and
                   isinstance(n.left.func, ast.Name) and n.left.func.id == "GetItemAnimType" and
                   len(n.ops) == 1 and isinstance(n.ops[0], ast.Eq) and
                   len(n.comparators) == 1 and isinstance(n.comparators[0], ast.Constant) and
                   n.comparators[0].value == 9 for n in ast.walk(node))
    if not any(isinstance(n, ast.If) and item_type_nine(n.test) and
               any(isinstance(r, ast.Return) and isinstance(r.value, ast.Name) and r.value.id == "State_15"
                   for r in n.body) for n in ast.walk(esp)):
        raise ValueError("source item animation type 9 no longer routes to ESD state 15")
    state15 = next(n for n in esp.body if isinstance(n, ast.ClassDef) and n.name == "State_15")
    enter = next(n for n in state15.body if isinstance(n, ast.FunctionDef) and n.name == "enter")
    motion = next(n for n in ast.walk(enter) if isinstance(n, ast.Call) and
                  isinstance(n.func, ast.Name) and n.func.id == "ChangeGeneralAnimCategorized")
    soul_clip = next(ast.literal_eval(k.value) for k in motion.keywords if k.arg == "anim_id")
    if soul_clip != 7501:
        raise ValueError("c0000 ESD machine 1 state 15 no longer uses verified soul-item clip 7501")
    tae_entry = next(e for e in Binder.from_path(src.path("chr/c0000.anibnd.dcx")).entries
                     if e.name.replace("\\", "/").rsplit("/", 1)[-1] == "a00.tae")
    consume = [e for e in parse_tae_ds1(tae_entry.data)[soul_clip] if e.type == 65]
    if len(consume) != 1 or abs(consume[0].start - 57 / 30) > 1e-5:
        raise ValueError("source soul-item clip must have one ConsumeCurrentGoods at frame 57")
    goods = tables["EquipParamGoods"].rows[400]
    effect = tables["SpEffectParam"].rows[goods["refId"]]
    if goods["goodsUseAnim"] != 9 or goods["refCategory"] != 2 or not goods["isConsume"] or effect["soul"] <= 0:
        raise ValueError("Soul of a Lost Undead source behavior differs")
    soul_item = {"goods": 400, "name": names["Item_name"][400], "goods_use_anim": goods["goodsUseAnim"],
                 "effect": goods["refId"], "souls": effect["soul"], "clip": soul_clip,
                 "consume_time": consume[0].start, "esd_machine": 1, "esd_state": 15}
    # Every other soul item: same verified ESD/TAE dispatch, its own source effect. The boss souls (700-711)
    # ask first (yesNoDialogMessageId).
    additional_soul_items = []
    for item in (*range(401, 410), *range(700, 712)):
        large_goods = tables["EquipParamGoods"].rows[item]
        large_effect = tables["SpEffectParam"].rows[large_goods["refId"]]
        if (large_goods["goodsUseAnim"] != 9 or large_goods["refCategory"] != 2 or
            not large_goods["isConsume"] or large_effect["soul"] <= 0 or
            any(large_effect[k] != 0 for k in ("changeHpRate", "changeHpPoint", "heroPointDamage", "effectEndurance"))):
            raise ValueError(f"Soul item {item} requires unsupported source effect semantics")
        additional_soul_items.append({**soul_item, "goods": item, "name": names["Item_name"][item],
                                      "effect": large_goods["refId"], "souls": large_effect["soul"],
                                      "confirm": bool(large_goods["yesNoDialogMessageId"])})
    definition = next(d for d in load_paramdefs(src.root).values() if "SP_EFFECT" in d.param_type)
    descriptions = {f.name: f.description for f in definition.fields.values()
                    if f.name in ("changeHpRate", "heroPointDamage")}
    humanity_items = []
    # Humanity, Twin Humanities and the Fire Keeper Souls (goodsUseAnim 6: clip 7570, asks first).
    keeper_clip = 7570
    keeper = [e for e in parse_tae_ds1(tae_entry.data)[keeper_clip] if e.type == 65]
    if len(keeper) != 1:
        raise ValueError("source Fire Keeper Soul clip must have one ConsumeCurrentGoods")
    for item, count in ((500, 1), (501, 2), *((i, 5) for i in range(390, 397))):
        goods = tables["EquipParamGoods"].rows[item]
        effect = tables["SpEffectParam"].rows[goods["refId"]]
        if (goods["goodsUseAnim"] != (6 if count == 5 else 9) or goods["refCategory"] != 2 or not goods["isConsume"] or
            effect["heroPointDamage"] != -count or effect["changeHpRate"] != -100 or
            effect["changeHpPoint"] != 0 or effect["effectEndurance"] != 0 or
            effect["motionInterval"] != 0 or effect["soul"] != 0):
            raise ValueError(f"source Humanity goods {item}: unsupported use/effect semantics")
        humanity_items.append({"goods": item, "name": names["Item_name"][item],
            "effect": goods["refId"], "goods_use_anim": goods["goodsUseAnim"],
            "humanity": -effect["heroPointDamage"], "heal_fraction": -effect["changeHpRate"] / 100,
            "heroPointDamage": effect["heroPointDamage"], "changeHpRate": effect["changeHpRate"],
            "stateInfo": effect["stateInfo"], "clip": keeper_clip if count == 5 else soul_clip,
            "consume_time": (keeper if count == 5 else consume)[0].start,
            "confirm": bool(goods["yesNoDialogMessageId"]),
            "esd_machine": 1, "esd_state": 15, "paramdef_descriptions": descriptions})
        if count == 5:
            del humanity_items[-1]["esd_machine"], humanity_items[-1]["esd_state"]
    from soulstruct.darksouls1r.maps import MSB
    from .item_data import read_lot
    msb = MSB.from_path(src.path("map/MapStudio/m18_01_00_00.msb"))
    pickups = []
    for treasure in msb.treasures:
        lot = read_lot(tables, treasure.item_lot_1)
        if not lot or len(lot.items()) != 1:
            continue
        item = lot.items()[0]
        part = treasure.treasure_part
        after = LATER_TREASURES.get(part.entity_id, 0) if part else 0
        if item.category != "goods" or (item.item_id != soul_item["goods"] and not after):
            continue
        if not part or treasure.is_hidden != bool(after) or treasure.is_in_chest or lot.flag <= 0 or item.base_point != 100:
            raise ValueError("soul treasure requires unsupported visibility/chest/random-lot semantics")
        xyz = [float(v) for v in part.translate]
        pickups.append({"part": part.name, "entity": part.entity_id, "lot": lot.lot_id,
                        "flag": lot.flag, "goods": item.item_id, "count": item.count,
                        "position_msb": xyz, "position_runtime": [xyz[0], xyz[1], -xyz[2]], "after": after})
    if [p["after"] for p in pickups] != [0, *LATER_TREASURES.values()]:
        raise ValueError("expected exactly one source Asylum soul-item treasure and those of the second visit")
    flask=tables["EquipParamGoods"].rows[201]
    healing=tables["SpEffectParam"].rows[flask["refId"]]
    if (flask["refCategory"]!=2 or healing["changeHpPoint"]>=0 or
        healing["changeHpRate"]!=0 or healing["effectEndurance"]!=0):
        raise ValueError("Estus requires unsupported healing effect semantics")
    estus={"goods":201,"effect":flask["refId"],"changeHpPoint":healing["changeHpPoint"],
           "source_heal":-healing["changeHpPoint"],"changeHpRate":healing["changeHpRate"],
           "effectEndurance":healing["effectEndurance"]}
    return {"schema": 1, "source_files": src.manifest(), "knight": {"chara_init": 3001, "slots": slots},
            "weapons": weapons, "soul_item": soul_item, "additional_soul_items": additional_soul_items, "humanity_items": humanity_items, "estus":estus,"map_treasures": pickups,
            "roll": {**roll_resources(esp, tables['MoveParam'].rows[0]),
                     "negative_stamina_esd_machine":0,"negative_stamina_states":negative_states},
            "arrow": {"clips": events, "behavior_param": 225000300,
            "bullet_id": behavior["refId"], "bullet": {k: v for k, v in bullet.items() if isinstance(v, (int, float))},
            "attack": {k: v for k, v in atk.items() if isinstance(v, (int, float))}},
            "notes": ["Raw source values. Damage normalization, ballistic integration and targeting remain runtime policies.",
                      "TAE type 2 words preserved: dummy 30, unknown 0, behavior judge 300, unknown 0."]}


def header(data: dict) -> str:
    slots = data["knight"]["slots"]
    bullet = data["arrow"]["bullet"]
    soul = data["soul_item"]
    return "\n".join([
        "// Generated by dsconv.gameplay.player_resources; see data/gameplay/asylum/player_resources.json.",
        "#pragma once", "#include <cstdint>", "namespace ds::gameplay::player_source {",
        f"constexpr uint32_t kKnightWeapon = {slots['equip_Wep_Right']};",
        f"constexpr uint32_t kKnightShield = {slots['equip_Wep_Left']};",
        f"constexpr float kEstusSourceHeal = {float(data['estus']['source_heal'])!r}f;",
        f"constexpr float kRollStaminaCost = {float(data['roll']['cost'])!r}f;",
        f"constexpr float kRollMinimumStamina = {float(data['roll']['minimum_stamina'])!r}f;",
        "constexpr uint32_t kKnightArmor[] = {" + ", ".join(str(slots[k]) for k in
            ("equip_Helm", "equip_Armer", "equip_Gaunt", "equip_Leg")) + "};",
        f"constexpr uint32_t kSoulGoods = {soul['goods']};",
        f"constexpr uint32_t kSoulReward = {soul['souls']};",
        f"constexpr uint32_t kSoulClip = {soul['clip']};",
        f"constexpr float kSoulConsumeTime = {soul['consume_time']!r}f;",
        f"constexpr uint32_t kKeeperSoulClip = {next(h['clip'] for h in data['humanity_items'] if h['humanity'] == 5)};",
        f"constexpr float kKeeperSoulConsumeTime = {next(h['consume_time'] for h in data['humanity_items'] if h['humanity'] == 5)!r}f;",
        "// confirm: the use asks Yes/No first (yesNoDialogMessageId).",
        "struct ResourceItem { uint32_t goods, souls, humanity; float heal_fraction; uint32_t clip; bool confirm; };",
        "constexpr ResourceItem kResourceItems[] = {",
        f"    {{{soul['goods']}, {soul['souls']}, 0, 0.0f, {soul['clip']}, false}},",
        *[f"    {{{s['goods']}, {s['souls']}, 0, 0.0f, {s['clip']}, {str(s['confirm']).lower()}}}," for s in data.get("additional_soul_items", [])],
        *[f"    {{{h['goods']}, 0, {h['humanity']}, {h['heal_fraction']!r}f, {h['clip']}, {str(h['confirm']).lower()}}}," for h in data["humanity_items"]],
        "};",
        "inline const ResourceItem* resourceItem(uint32_t id) {",
        "    for(const auto& item:kResourceItems)if(item.goods==id)return &item;",
        "    return nullptr;",
        "}",
        "// Supported open MSB treasures. entity=-1 is original: bind by part name, never invent an ID.",
        "// after: the flag that brings it, 0: always there.",
        "struct MapTreasure { const char* part; int32_t entity; uint32_t lot, flag, goods, count; float x,y,z; uint32_t after=0; };",
        "constexpr MapTreasure kMapTreasures[] = {",
        *["    {" + json.dumps(t["part"]) + f", {t['entity']}, {t['lot']}, {t['flag']}, {t['goods']}, {t['count']}, " +
          ", ".join(f"{v!r}f" for v in t["position_runtime"]) + (f", {t['after']}" if t["after"] else "") + "}," for t in data["map_treasures"]],
        "};",
        "// BulletParam 25000. Aiming and integration policy are not encoded in these fields.",
        *[f"constexpr float kArrow{name} = {float(bullet[key])!r}f;" for name, key in (
            ("Speed", "initVellocity"), ("Acceleration", "accelInRange"), ("MaxSpeed", "maxVellocity"),
            ("Gravity", "gravityInRange"), ("Range", "dist"), ("FarAcceleration", "accelOutRange"),
            ("FarGravity", "gravityOutRange"), ("Lifetime", "life"), ("Radius", "hitRadius"))],
        f"constexpr uint32_t kArrowAttackPhysical = {data['arrow']['attack']['atkPhys']};",
        "} // namespace ds::gameplay::player_source", ""])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=Path("data/gameplay/asylum/player_resources.json"))
    ap.add_argument("--header", type=Path, default=Path("src/gameplay/progression/player_source_tables.h"))
    args = ap.parse_args()
    data = extract(args.game_dir)
    args.out.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    args.header.write_text(header(data))


if __name__ == "__main__":
    main()
