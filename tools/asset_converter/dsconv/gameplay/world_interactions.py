"""Original MSB/ObjAct/EMEVD identities for the three supported maps.

This is a numeric binding extractor, not an EMEVD interpreter. Unimplemented
qualifiers and event-owned objects remain explicit in the generated table.
"""
from pathlib import Path
import argparse
import json

from ..gameparam import scan_gameparam
from .sources import Sources
from . import event_data as E, item_data as I

MAPS = {"m18_01_00_00": 1801, "m10_02_00_00": 1002, "m10_01_00_00": 1001}
BURG_DOOR_MODELS = {"o1305", "o1306", "o1308", "o1310", "o1312", "o1313", "o1314", "o1317"}
FIRELINK_DOOR_MODELS = {"o1465"}        # the lift room; dsconv.gameplay.map_doors makes it a live door
# The door between Firelink and the aqueduct is an object of the Burg that no ObjAct names: EMEVD 11010101 opens it from
# the aqueduct and 11010102 answers on the other side. It stands on the floor of Firelink (h0030B2/h0031B2).
AQUEDUCT_DOOR, OPENS, REFUSES = 1011320, 11010101, 11010102
OPEN_SIDE_EFFECT, OTHER_SIDE_MESSAGE = 4150, 10010161


def aqueduct_door(ev) -> dict:
    """The door's row from its two events: slot 0 of each."""
    opens = [i for i in ev.instances if i.event_id == OPENS and AQUEDUCT_DOOR in i.args.values()]
    refuses = [i for i in ev.instances if i.event_id == REFUSES and AQUEDUCT_DOOR in i.args.values()]
    if len(opens) != 1 or len(refuses) != 1:
        raise ValueError("the aqueduct door's events changed")
    a = opens[0].args
    if (a["dummy_id"], a["dummy_id_1"], refuses[0].args["dummy_id"]) != (101, 121, 100):
        raise ValueError("the aqueduct door opens from another side")
    if not E.find(ev.event(REFUSES).calls, "DisplayDialog", text=OTHER_SIDE_MESSAGE):
        raise ValueError("the aqueduct door's message changed")
    return dict(part="o1308", entity=AQUEDUCT_DOOR, model="o1308", family="Door", param=0, msb_flag=0,
                opened_flag=OPENS + opens[0].slot, requirement_type=2, requirement=OPEN_SIDE_EFFECT, alternate_type=0,
                alternate=0, pass_flag=0, player_animation=int(a["animation_id_1"]), object_animation=int(a["animation_id"]),
                failed_message=OTHER_SIDE_MESSAGE, constructor_disabled=False,
                event_bindings=[dict(event=i.event_id, slot=i.slot, args=i.args) for i in opens + refuses])


def pull_sides(src, doors: list[dict]) -> list[dict]:
    """Doors open from both sides (0x315FD0): the marker 120 of the model is the place on the side it swings to."""
    from ..animated_objects import load_object_binders, dummy_frame
    stands, out = {}, []
    for r in doors:
        if r["family"] != "Door":
            continue
        if r["model"] not in stands:
            binders = load_object_binders(src.path(f"obj/{r['model']}.objbnd.dcx").parent, r["model"])
            handle, _ = dummy_frame(binders, 100)
            stand, _ = dummy_frame(binders, 120)
            other, _ = dummy_frame(binders, 121)
            if (stand[2] - handle[2]) * (other[2] - handle[2]) >= 0:
                raise ValueError(f"{r['model']}: both places are on one side")
            stands[r["model"]] = stand
        out.append(dict(map_id=r["map_id"], entity=r["entity"], stand=stands[r["model"]]))
    return out


def extract(game: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    src = Sources.open(game)
    src.path("param/GameParam/GameParam.parambnd.dcx")
    src.path("paramdef/paramdef.paramdefbnd.dcx")
    tables, report = scan_gameparam(src.root)
    if any("error" in row for row in report["tables"].values()):
        raise ValueError("source GameParam decoding failed")
    from ..animated_objects import source_chest_rotation
    doors, ladders, chests, rotations = [], [], [], []
    for name, map_id in MAPS.items():
        msb = MSB.from_path(src.path(f"map/MapStudio/{name}.msb"))
        ev = E.load_script(src, f"event/{name}.emevd.dcx", name)
        for act in msb.obj_acts:
            part = act.obj_act_part
            if not part or not part.model:
                raise ValueError(f"{name}: ObjAct has no source object")
            rotation = source_chest_rotation(part)
            if rotation is not None:
                rotations.append(dict(map_id=map_id, entity=int(part.entity_id), part=part.name,
                                      rotation=rotation, source_rotation_degrees=list(part.rotate)))
            param = int(act.obj_act_param_id)
            if param == -1:
                param = int(part.model.name[1:])
            row = I.obj_act(tables, param)
            if row is None:
                raise ValueError(f"{name}/{part.name}: ObjActParam {param} missing")
            entity = int(part.entity_id)
            bindings = []
            for inst in ev.instances:
                if entity not in inst.args.values():
                    continue
                activated = E.find(ev.resolved(inst), "ObjectActivated")
                if activated:
                    bindings.append((inst, activated))
            flags = {int(c.args["obj_act_id"]) for _, calls in bindings for c in calls
                     if isinstance(c.args.get("obj_act_id"), int) and c.args["obj_act_id"] > 0}
            if len(flags) > 1:
                raise ValueError(f"{name}/{part.name}: ambiguous activation flags {flags}")
            activation = next(iter(flags), 0)
            msb_flag = int(act.obj_act_flag)
            opened = activation or (msb_flag if msb_flag > 0 else 0)
            family = "Event"
            if map_id == 1801:
                family = "Asylum"
            elif part.model.name == "o0110":
                family = "Chest"
            elif map_id == 1001 and part.model.name in BURG_DOOR_MODELS or \
                    map_id == 1002 and part.model.name in FIRELINK_DOOR_MODELS:
                family = "Door"
            # o1318 is controlled by the already accepted actor ambush11010111.
            if entity == 1011318:
                family = "Event"
            if family == "Chest" and bindings:
                # The recovery chest1021690 has a different owner and no MSB
                # treasure. Never give it the ordinary chest lifecycle.
                if len(bindings) != 1:
                    raise ValueError(f"{name}/{part.name}: ambiguous chest owner")
                inst, _ = bindings[0]
                owner = ev.event(inst.event_id)
                calls = ev.resolved(inst)
                waits = E.find(calls, "WaitFrames")
                if (inst.event_id not in (11020700, 11010650) or
                        len(waits) != 1 or waits[0].args.get("frames") != 10 or
                        not E.find(calls, "EnableTreasure", obj=entity) or
                        not E.find(calls, "EndOfAnimation", obj=entity, animation_id=0) or
                        not E.find(calls, "DisableObjectActivation", obj=entity) or
                        int(tables["ObjActParam"].rows[param]["eventKickTiming"]) != 1 or
                        int(tables["ObjActParam"].rows[param]["chrSorbType"]) != 1):
                    raise ValueError(f"{name}/{part.name}: source chest lifecycle changed")
                treasures = [t for t in I.treasures(msb) if t["part"] == part.name and t["in_chest"]]
                if len(treasures) != 1 or len(treasures[0]["lots"]) != 1:
                    raise ValueError(f"{name}/{part.name}: unreviewed treasure ownership")
                lot = treasures[0]["lots"][0]
                loot = []
                for lid in I.lot_chain(tables, lot):
                    source_lot = I.read_lot(tables, lid)
                    items = source_lot.items()
                    if (source_lot.flag <= 0 or len(items) != 1 or
                            any(s.base_point > 0 and s.item_id <= 0 for s in source_lot.slots) or
                            items[0].base_point <= 0):
                        raise ValueError(f"{name}/{part.name}: chest requires nondeterministic loot adapter")
                    loot.append(source_lot.to_dict())
                chests.append(dict(map_id=map_id, entity=entity, part=part.name,
                                   event=inst.event_id, slot=inst.slot,
                                   opened_flag=inst.event_id + inst.slot,
                                   activation=activation, delay_frames=10, lot=lot, loot=loot,
                                   collision="retained: source event never disables object/collision",
                                   source_line=owner.line))
            ctor_disabled = any(c.name == "DisableObjectActivation" and not c.guards and
                                c.args.get("obj") == entity for c in ev.event(0).calls)
            doors.append(dict(map=name, map_id=map_id, part=part.name, entity=entity,
                              model=part.model.name, family=family, param=param,
                              msb_flag=max(0, msb_flag), opened_flag=opened,
                              requirement_type=int(row["spQualifiedType"]),
                              requirement=int(row["spQualifiedId"]),
                              alternate_type=int(row["spQualifiedType2"]),
                              alternate=int(row["spQualifiedId2"]),
                              pass_flag=max(0, int(row["spQualifiedPassEventFlag"])),
                              player_animation=int(row["playerAnimId"]),
                              object_animation=int(row["objAnimId"]),
                              failed_message=int(row["actionFailedMsgId"]),
                              constructor_disabled=ctor_disabled,
                              event_bindings=[dict(event=i.event_id, slot=i.slot, args=i.args)
                                              for i, _ in bindings]))
        if map_id == 1001:      # seen and used from both maps, saved once
            door = aqueduct_door(ev)
            doors += [dict(door, map=name, map_id=1002), dict(door, map=name, map_id=1001)]
        calls = [c for e in ev.events.values() for c in e.calls if c.name == "RegisterLadder"]
        for entity in sorted({c.args["obj"] for c in calls}):
            matches = [p for p in msb.objects if p.entity_id == entity]
            if len(matches) != 1:
                raise ValueError(f"{name}: source ladder {entity} not unique")
            p = matches[0]
            registrations = [c for c in calls if c.args["obj"] == entity]
            require = 11810900 if entity == 1811141 else 11010100 if entity == 1011149 else 0
            if require:
                # Pin the actual conditional registration/event identity. Do not
                # turn proximity into completion of the prerequisite.
                owner = 11815382 if entity == 1811141 else 11010100
                owner_calls = ev.event(owner).calls
                if not E.find(owner_calls, "RegisterLadder", obj=entity):
                    raise ValueError("conditional ladder registration changed")
                if entity == 1811141 and not E.find(owner_calls, "FlagEnabled", flag=require):
                    raise ValueError("Asylum basement source defeat prerequisite changed")
            ladders.append(dict(map=name, map_id=map_id, part=p.name, entity=entity,
                                x=float(p.translate.x), y=float(p.translate.y), z=-float(p.translate.z),
                                requires_flag=require,
                                start=registrations[0].args["start_climbing_flag"],
                                stop=registrations[0].args["stop_climbing_flag"]))
    from ..animated_objects import load_object_binders, dummy_frame
    source_object = src.path("obj/o1208.objbnd.dcx")
    binding = load_object_binders(source_object.parent, "o1208")
    stand, facing = dummy_frame(binding, 192)
    prompt, _ = dummy_frame(binding, 194)
    burg = E.load_script(src, "event/m10_01_00_00.emevd.dcx", "m10_01_00_00")
    calls = burg.event(11010100).calls
    if not E.find(calls, "ForceAnimation", entity=1011149, animation_id=0):
        raise ValueError("source shortcut object animation changed")
    if {r['entity'] for r in rotations} != {1021650, 1021651, 1021652, 1021653}:
        raise ValueError('source Firelink chest rotation bindings are incomplete')
    return dict(doors=doors, pull_sides=pull_sides(src, doors), ladders=ladders, chests=chests, chest_rotations=rotations, sources=src.manifest(),
                shortcut=dict(entity=1011149,event=11010100,stand=stand,facing=facing,prompt=prompt,
                              player_clip=8005,object_clip=0,delay=.5,range=1.5,facing_angle=60),
                qualifier_policy="Primary goods and explicit second goods/Master Key are alternatives. "
                "SpEffect qualification is not approximated. Existing Asylum adapter is retained.")


def header(data: dict) -> str:
    lines = ["// Generated by dsconv.gameplay.world_interactions; numeric original source bindings.",
             "#pragma once", "#include <cstdint>", '#include "asylum_source_tables.h"',
             "namespace ds::gameplay::world_source {",
             "enum class ObjectKind : uint8_t { Asylum, Door, Chest, Event };",
             "struct Object { uint32_t map, entity; const char* part; ObjectKind kind;",
             " uint32_t param, msb_flag, opened_flag, requirement, alternate, pass_flag, player_clip, object_clip;",
             " int32_t failed_message; uint8_t requirement_type, alternate_type; bool constructor_disabled; };",
             "constexpr Object kObjects[] = {"]
    for r in data["doors"]:
        values = [r[k] for k in ("param", "msb_flag", "opened_flag", "requirement", "alternate",
                                 "pass_flag", "player_animation", "object_animation", "failed_message",
                                 "requirement_type", "alternate_type")]
        lines.append(f' {{{r["map_id"]},{r["entity"]},"{r["part"]}",ObjectKind::{r["family"]},' +
                     ",".join(map(str, values)) + (",true}," if r["constructor_disabled"] else ",false},"))
    lines += ["};", "// Where the one who pulls a door stands, in the space of its model.",
              "struct PullSide { uint32_t map, entity; float stand[3]; };", "constexpr PullSide kPullSides[] = {"]
    lines += [f' {{{r["map_id"]},{r["entity"]},{{' + ",".join(f"{v:.9f}f" for v in r["stand"]) + "}}," for r in data["pull_sides"]]
    lines += ["};", "struct ChestRotation { uint32_t map, entity; const char* part; float rotation[4]; };",
              "inline constexpr ChestRotation kChestRotations[] = {"]
    for r in data['chest_rotations']:
        lines.append(f' {{{r["map_id"]},{r["entity"]},"{r["part"]}",{{' +
                     ','.join(f'{v:.9f}f' for v in r['rotation']) + '}},')
    lines += ["};", "struct Ladder { uint32_t map, entity, require_flag, start, stop; float x,y,z; };",
              "constexpr Ladder kLadders[] = {"]
    for r in data["ladders"]:
        lines.append(" {" + ",".join(str(r[k]) for k in ("map_id", "entity", "requires_flag", "start", "stop")) +
                     "," + ",".join(f'{r[k]:.9f}f' for k in ("x", "y", "z")) + "},")
    lines += ["};"]
    lines += ["struct Chest { uint32_t map,entity,opened_flag,lot; float delay; };",
              "constexpr Chest kChests[] = {"]
    for c in data["chests"]:
        lines.append(" {" + ",".join(str(c[k]) for k in ("map_id", "entity", "opened_flag", "lot")) +
                     f',{c["delay_frames"] / 30.:.9f}f' + "},")
    lines += ["};", "constexpr asylum_source::LotItem kChestLotItems[] = {"]
    categories = {"weapon": "Weapon", "protector": "Protector", "accessory": "Accessory", "goods": "Goods"}
    rows, first = [], 0
    for c in data["chests"]:
        for i, lot in enumerate(c["loot"]):
            items = [s for s in lot["slots"] if s["item"] and s["base_point"] > 0]
            for item in items:
                lines.append(f' {{asylum_source::ItemCategory::{categories[item["category"]]},{item["item"]},{item["count"]}}},')
            nxt = c["loot"][i+1]["lot"] if i+1 < len(c["loot"]) else 0
            rows.append((lot["lot"], lot["get_item_flag"], nxt, first, len(items)))
            first += len(items)
    if first > 255:
        raise ValueError("source chest item index exceeds existing LotRow representation")
    lines += ["};", "constexpr asylum_source::LotRow kChestLotRows[] = {"]
    lines += [" {" + ",".join(map(str, r)) + "}," for r in rows]
    lines += ["};"]
    s = data["shortcut"]
    lines += ["struct Shortcut { uint32_t entity,event,player_clip,object_clip; float delay,range,angle; float stand[3],facing[3],prompt[3]; };",
              "constexpr Shortcut kBurgShortcut={" + ",".join(str(s[k]) for k in ("entity","event","player_clip","object_clip")) + "," +
              ",".join(f'{s[k]:.9f}f' for k in ("delay","range","facing_angle")) + "," +
              ",".join("{"+",".join(f'{v:.9f}f' for v in s[k])+"}" for k in ("stand","facing","prompt")) + "};"]
    return "\n".join(lines + ["} // namespace ds::gameplay::world_source", ""])


def main():
    p = argparse.ArgumentParser()
    p.add_argument("game", type=Path)
    p.add_argument("--json", required=True, type=Path)
    p.add_argument("--header", required=True, type=Path)
    args = p.parse_args()
    data = extract(args.game)
    args.json.parent.mkdir(parents=True, exist_ok=True)
    args.header.parent.mkdir(parents=True, exist_ok=True)
    args.json.write_text(json.dumps(data, indent=2) + "\n")
    args.header.write_text(header(data))


if __name__ == "__main__":
    main()
