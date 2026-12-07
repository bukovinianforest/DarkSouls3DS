"""Undead Asylum (m18_01_00_00) gameplay datasets.

Each statement a dataset makes about an event, a talk state, an MSB entry or a param row is looked up
in the decoded files (`need`, `row`, `msb_entry`); a statement the files do not support stops the
extraction with `ExtractionError`, so a dataset cannot drift from the sources it lists.

Text policy: the datasets hold ids, numbers and positions. Names, descriptions, prompts and dialogue
are referenced by FMG table and id; `aliases` are developer handles (snake_case of the English item
or character name). The text itself goes only to the local output (`local_text`), which the
repository ignores (assets/generated/).
"""
from __future__ import annotations

import re
from dataclasses import dataclass

from .. import coords
from ..gameparam import scan_gameparam
from . import SCHEMA
from . import dialogue_data as D
from . import event_data as E
from . import item_data as I
from . import npc_data as N
from .sources import FMG_BINDERS, Sources, fmg_tables, tool_versions

MAP = "m18_01_00_00"
EMEVD_MAP = f"event/{MAP}.emevd.dcx"
EMEVD_COMMON = "event/common.emevd.dcx"
MSB_FILE = f"map/MapStudio/{MAP}.msb"
PARAM_FILE = "param/GameParam/GameParam.parambnd.dcx"
PARAMDEF_FILE = "paramdef/paramdef.paramdefbnd.dcx"
TALK_FILE = f"script/talk/{MAP}.talkesdbnd.dcx"
OSCAR, HOLLOW_OSCAR, OSCAR_TALK = 6023, 6024, 181602
ASYLUM_DEMON, STRAY_DEMON = 1810800, 1810810

TEXT_POLICY = ("No game text: names, descriptions, prompts and dialogue are referenced by FMG table and id. "
               "Aliases are developer handles (snake_case of the English name). The text is written only to the "
               "local output under assets/generated/gameplay_data/, which git ignores.")

RULES = {
    "event_flag": "INFERRED engine rule: an event's own flag (same id) is on once the event ends without "
                  "RESTART. Evidence: events test ThisEventFlagEnabled() without setting their own flag "
                  "(11810211, 11810110 before its EnableFlag).",
    "slot_flag": "DERIVED: ThisEventSlotFlag* reads event id + slot. Evidence: the 7 slots of 11810100 "
                 "receive ObjAct ids 11810100..11810106, which equal event id + slot.",
    "lot_chain": "INFERRED engine rule: awarding item lot N also awards the consecutive rows N+1, N+2, ... "
                 "(each skipped when its getItemFlagId is on). Evidence: 11810300 sets and clears the item "
                 "flags of 1081 and 2661 as a group with 2660, which only matters if 1080 and 2660 also "
                 "award their next rows.",
    "conversation_rows": "INFERRED: a TalkToPlayer start row plays the consecutive TalkParam rows after it.",
    "obj_act_default_param": "INFERRED: an MSB ObjAct with obj_act_param_id -1 uses the ObjActParam row of "
                             "the object's model number (o8540 -> 8540). Rows 8540, 8541 and 8544 exist and "
                             "only those models use -1; the other doors name 8537..8539 explicitly.",
    "bonfire_spawn": "INFERRED pairing: bonfire object 18119NN, its talk character 18109NN and spawn point "
                     "18129NN share the suffix; the spawn point events are named as bonfire revival points.",
    "runtime_coords": "DERIVED: runtime = (x, y, -z), yaw negated (dsconv.coords).",
    "reinforce_level": "DERIVED: a weapon or armour id without its own EquipParam row is base id (id rounded "
                       "down to a multiple of 100) + upgrade level, the level read from ReinforceParam row "
                       "reinforceTypeId + level. Evidence: every EquipParamWeapon id is a multiple of 100 "
                       "(1245 rows) and ReinforceParam rows come in runs reinforceTypeId + 0..n.",
}


class ExtractionError(RuntimeError):
    pass


# --------------------------------------------------------------------------------------------
# Provenance

STRENGTH = {"CONFIRMED": 3, "DERIVED": 2, "INFERRED": 1, "UNKNOWN": 0}


def rule_label(rule: str) -> str:
    return RULES[rule].split(":")[0].split()[0]


def prov(label: str, sources: list, assumptions=(), rule=None) -> dict:
    """Provenance record. `rule` (a RULES key, or several) also caps the label: a record is no stronger
    than the weakest rule it depends on; `evidence_label` then keeps the label of the cited records."""
    rules = sorted({r for r in ([rule] if isinstance(rule, str) else rule or ()) if r})
    evidence = label
    for r in rules:
        if STRENGTH[rule_label(r)] < STRENGTH[label]:
            label = rule_label(r)
    d = {"label": label, "sources": sources}
    if label != evidence:
        d["evidence_label"] = evidence      # what the cited records alone establish
    if assumptions:
        d["assumptions"] = list(assumptions)
    if rules:
        d["rule"] = rules[0] if len(rules) == 1 else rules
    return d


def s_ev(script: E.EventScript, event_id: int, slot: int | None = None, call: E.Call | None = None) -> dict:
    d = {"file": script.file, "record": f"event {event_id}" + (f" slot {slot}" if slot is not None else "")}
    if call is not None:
        d["instruction"] = call.name
        d["evs_line"] = call.line
    return d


def s_param(table: str, row: int, *fields: str) -> dict:
    d = {"file": PARAM_FILE, "record": f"{table}[{row}]"}
    if fields:
        d["fields"] = list(fields)
    return d


def s_msb(kind: str, name: str, entity: int | None = None) -> dict:
    d = {"file": MSB_FILE, "record": f"{kind} {name}"}
    if entity:
        d["entity"] = entity
    return d


def s_esd(state: int | None = None, talk_id: int = OSCAR_TALK) -> dict:
    return {"file": TALK_FILE, "record": f"t{talk_id}" + (f" state {state}" if state is not None else "")}


def text_ref(table: str, tid: int) -> dict:
    binder = "item" if table in ("Item_name", "Weapon_name", "Armor_name", "Accessory_name", "NPC_name",
                                 "Place_name", "Item_description", "Weapon_description") else "menu"
    return {"fmg": table, "id": tid, "file": FMG_BINDERS[binder]}


def alias(name: str | None) -> str | None:
    if not name:
        return None
    return re.sub(r"[^a-z0-9]+", "_", name.lower().replace("'", "")).strip("_")


# --------------------------------------------------------------------------------------------
# Decoded sources

@dataclass
class Context:
    src: Sources
    ev: E.EventScript
    common: E.EventScript
    talk: dict
    tables: dict
    msb: object
    fmg: dict
    fmg_report: dict

    @classmethod
    def load(cls, game_dir) -> "Context":
        from soulstruct.darksouls1r.maps import MSB
        src = Sources.open(game_dir)
        ev = E.load_script(src, EMEVD_MAP, MAP)
        common = E.load_script(src, EMEVD_COMMON, "common")
        talk = D.load_talk_scripts(src, MAP)
        src.path(PARAM_FILE), src.path(PARAMDEF_FILE)  # read by scan_gameparam; recorded here
        tables, report = scan_gameparam(src.root)
        bad = {k: v for k, v in report["tables"].items() if "error" in v}
        if bad:
            raise ExtractionError(f"GameParam tables failed to decode: {bad}")
        msb = MSB.from_path(src.path(MSB_FILE))
        fmg, fmg_report = fmg_tables(src)
        return cls(src, ev, common, talk, tables, msb, fmg, fmg_report)

    # lookups that fail loudly ----------------------------------------------------------------
    def row(self, table: str, row_id: int) -> dict:
        r = self.tables[table].rows.get(row_id)
        if r is None:
            raise ExtractionError(f"{table}[{row_id}] does not exist")
        return r

    def msb_entry(self, entity: int):
        """The MSB entry with this entity id. Dummy objects that repeat an object's id (the class
        treasure objects 1811601..1811612) are skipped in favour of the object."""
        if not hasattr(self, "_by_entity"):
            by = {}
            for st in ("EVENT_PARAM_ST", "POINT_PARAM_ST", "PARTS_PARAM_ST"):
                for e in self.msb.get_supertype_list(st):
                    i = e.get_entity_id()
                    if i > 0:
                        by.setdefault(i, []).append(e)
            self._by_entity = {i: next((e for e in es if "Dummy" not in type(e).__name__), es[0]) for i, es in by.items()}
        return self._by_entity.get(entity)

    def name(self, table: str, tid: int) -> str | None:
        return self.fmg.get(table, {}).get(tid)

    def text_table(self, tid: int, prefer=("Event_text", "Conversation", "Menu_text", "Talk_menu")) -> str | None:
        """FMG table that holds `tid` (preferred tables first); None when no table has it."""
        for t in list(prefer) + sorted(self.fmg):
            if tid in self.fmg.get(t, {}):
                return t
        return None


def need(script: E.EventScript, event_id: int, name: str, /, slot: int | None = None,
         condition: bool | None = None, **args) -> E.Call:
    calls = script.resolved(script.instance(event_id, slot)) if slot is not None else script.event(event_id).calls
    hits = E.find(calls, name, condition, **args)
    if not hits:
        where = f"{script.name} event {event_id}" + (f" slot {slot}" if slot is not None else "")
        raise ExtractionError(f"{where}: no {name}({args})")
    return hits[0]


def need_esd(ctx: Context, state_id: int, name: str, talk_id: int = OSCAR_TALK, **args) -> D.Command:
    s = ctx.talk[talk_id].states.get(state_id)
    if s is None:
        raise ExtractionError(f"t{talk_id}: no state {state_id}")
    for c in s.enter + s.exit:
        if c.name == name and all(c.args.get(k) == v for k, v in args.items()):
            return c
    raise ExtractionError(f"t{talk_id} state {state_id}: no {name}({args})")


def runtime(t) -> list[float]:
    return [round(float(v), 3) for v in coords.game_point_to_runtime([float(c) for c in t])]


def entity_record(ctx: Context, entity: int) -> dict:
    e = ctx.msb_entry(entity)
    if e is None:
        return {"entity": entity, "in_msb": False}
    kind = type(e).__name__.removeprefix("MSB")
    d = {"entity": entity, "in_msb": True, "msb_type": kind, "msb_name": e.name}
    if getattr(e, "model", None) is not None:
        d["model"] = e.model.name
    if hasattr(e, "translate"):
        d["position_msb"] = [round(float(v), 3) for v in e.translate]
        d["position_runtime"] = runtime(e.translate)
    shape = getattr(e, "shape", None)
    if shape is not None:
        d["shape"] = {type(shape).__name__.removesuffix("Shape").lower():
                      {k: round(float(getattr(shape, k)), 3) for k in ("radius", "width", "depth", "height")
                       if hasattr(shape, k)}}
        if hasattr(e, "rotate"):
            # MSB Euler degrees; runtime box tests need the yaw (Y) to stay axis-aligned.
            d["rotation_msb"] = [round(float(v), 3) for v in e.rotate]
    return d


# --------------------------------------------------------------------------------------------
# Items

def item_name_table(category: str) -> str:
    return I.NAME_FMG[category]


REINFORCE_OF = {"weapon": "ReinforceParamWeapon", "protector": "ReinforceParamProtector"}


def item_record(ctx: Context, category: str, item_id: int) -> dict:
    row = I.item_row(ctx.tables, category, item_id)
    name = ctx.name(item_name_table(category), item_id)
    d = {"category": category, "id": item_id, "alias": alias(name),
         "name": text_ref(item_name_table(category), item_id),
         "description": text_ref(I.DESCRIPTION_FMG[category], item_id)}
    if row is None and category in REINFORCE_OF and item_id % 100:
        base_id, level = item_id - item_id % 100, item_id % 100
        base = I.item_row(ctx.tables, category, base_id)
        if base is not None:
            table = REINFORCE_OF[category]
            rrow = base["reinforceTypeId"] + level
            exists = rrow in ctx.tables[table].rows
            d["reinforce"] = {"base_id": base_id, "level": level, "reinforce_param": table,
                              "reinforce_row": rrow, "reinforce_row_exists": exists}
            srcs = [s_param(I.PARAM_OF[category], base_id), s_param(table, rrow)]
            d["provenance"] = (prov("DERIVED", srcs, rule="reinforce_level") if exists else
                               prov("UNKNOWN", srcs, [f"{table} has no row {rrow}: level {level} is beyond the "
                                                      f"upgrade rows of reinforce type {base['reinforceTypeId']}; "
                                                      "how the engine resolves it is not in these files"],
                                    rule="reinforce_level"))
            return d
    if row is None:
        d["provenance"] = prov("UNKNOWN", [s_param(I.PARAM_OF[category], item_id)],
                               ["no param row for this id"])
        return d
    if category == "goods":
        d["goods"] = I.goods_facts(ctx.tables, item_id)
    d["provenance"] = prov("CONFIRMED", [s_param(I.PARAM_OF[category], item_id)])
    return d


def lot_record(ctx: Context, lot_id: int, context: str = "") -> dict:
    lot = I.read_lot(ctx.tables, lot_id)
    if lot is None:
        return {"lot": lot_id, "exists": False, "note": context or None,
                "provenance": prov("CONFIRMED", [s_param("ItemLotParam", lot_id)],
                                   ["the row does not exist in this install; awarding it gives nothing (UNKNOWN runtime effect)"])}
    d = lot.to_dict()
    d["exists"] = True
    chain = I.lot_chain(ctx.tables, lot_id)
    if len(chain) > 1:
        d["chain"] = chain
        d["chain_rule"] = "lot_chain"
        d["chain_lots"] = [I.read_lot(ctx.tables, x).to_dict() for x in chain[1:]]
    if context:
        d["note"] = context
    d["provenance"] = prov("CONFIRMED", [s_param("ItemLotParam", x) for x in chain or [lot_id]],
                           rule="lot_chain" if len(chain) > 1 else None)
    return d


DOORS = (  # (slot of 11810100, object entity)
    (0, 1811100), (1, 1811101), (2, 1811102), (3, 1811103), (4, 1811104), (5, 1811105), (6, 1811106))


def obj_act_of(ctx: Context, obj: int) -> tuple:
    """(MSB ObjAct event, ObjActParam id, how the id was found)."""
    for oa in ctx.msb.obj_acts:
        if oa.obj_act_part is not None and oa.obj_act_part.entity_id == obj:
            pid = oa.obj_act_param_id
            if pid == -1:
                return oa, int(oa.obj_act_part.model.name[1:]), "obj_act_default_param"
            return oa, pid, None
    raise ExtractionError(f"no MSB ObjAct for object {obj}")


def door_records(ctx: Context) -> list[dict]:
    out = []
    for slot, obj in DOORS:
        inst = ctx.ev.instance(11810100, slot)
        if inst.args["obj"] != obj:
            raise ExtractionError(f"11810100 slot {slot} is object {inst.args['obj']}, expected {obj}")
        act = need(ctx.ev, 11810100, "ObjectActivated", slot=slot)
        en = need(ctx.ev, 11810100, "EnableFlag", slot=slot, flag=inst.args["obj_act_id"])
        oa, pid, rule = obj_act_of(ctx, obj)
        req = I.obj_act(ctx.tables, pid)
        rec = {"object": entity_record(ctx, obj), "obj_act_id": inst.args["obj_act_id"],
               "msb_obj_act": {"name": oa.name, "obj_act_flag": oa.obj_act_flag or None,
                               "obj_act_state": oa.obj_act_state, "obj_act_param_id": oa.obj_act_param_id},
               "obj_act_param": pid, "obj_act_param_rule": rule, "requirement": req["requires"] if req else None,
               "pass_flag": req["spQualifiedPassEventFlag"] if req and req["spQualifiedPassEventFlag"] > 0 else None,
               "prompt": text_ref("Event_text", req["actionEnableMsgId"]) if req else None,
               "failed_message": text_ref("Event_text", req["actionFailedMsgId"]) if req and req["actionFailedMsgId"] > 0 else None,
               "after_open_dialog": text_ref("Event_text", inst.args["text"]) if inst.args["text"] else None,
               "player_animation": req["playerAnimId"] if req else None,
               "opened_flag": inst.args["obj_act_id"], "slot_flag": E.slot_flag(11810100, slot),
               "constructor_disables_activation": bool(E.find(ctx.ev.event(0).calls, "DisableObjectActivation", obj=obj)),
               "provenance": prov("CONFIRMED", [s_ev(ctx.ev, 11810100, slot, act), s_ev(ctx.ev, 11810100, slot, en),
                                                s_msb("ObjAct", oa.name), s_param("ObjActParam", pid)],
                                  ["pass_flag (spQualifiedPassEventFlag) semantics are not stated: INFERRED to waive the requirement"],
                                  rule=rule)}
        out.append(rec)
    return out


def class_treasures(ctx: Context) -> list[dict]:
    """Event 11810400: per starting class, three treasure objects are enabled (and the rest disabled)."""
    out = []
    by_part = {t["part_entity"]: t for t in I.treasures(ctx.msb) if t["part_entity"]}
    for inst in ctx.ev.instances_of(11810400):
        objs = sorted({inst.args["obj"], inst.args["obj_1"], inst.args["obj_2"]})
        need(ctx.ev, 11810400, "PlayerClass", slot=inst.slot, class_type=inst.args["class_type"])
        lots = []
        for o in objs:
            for lot in by_part[o]["lots"]:
                lots.append(lot_record(ctx, lot))
        out.append({"slot": inst.slot, "class_type": inst.args["class_type"], "treasure_objects": objs,
                    "lots": lots, "provenance": prov("CONFIRMED", [s_ev(ctx.ev, 11810400, inst.slot)] +
                                                     [s_msb("Treasure", by_part[o]["msb_event"], o) for o in objs])})
    return out


def snuggly_trades(ctx: Context) -> list[dict]:
    out = []
    lot_of = {i.args["flag"]: i for i in ctx.ev.instances_of(11815110)}
    for inst in ctx.ev.instances_of(11810641):
        cat = I.EVENT_ITEM_TYPE[inst.args["item_type"]]
        reward = lot_of.get(inst.args["flag"])
        out.append({"slot": inst.slot, "offer": {"category": cat, "id": inst.args["item"]},
                    "trade_flag": inst.args["flag"], "done_flag": inst.args["flag_1"],
                    "reward_lot": lot_record(ctx, reward.args["item_lot"]) if reward else None,
                    "provenance": prov("CONFIRMED", [s_ev(ctx.ev, 11810641, inst.slot)] +
                                       ([s_ev(ctx.ev, 11815110, reward.slot)] if reward else []))})
    return out


def build_items(ctx: Context) -> dict:
    treasures = []
    for t in I.treasures(ctx.msb):
        rec = dict(t)
        rec["lots"] = [lot_record(ctx, x) for x in t["lots"]]
        rec["provenance"] = prov("CONFIRMED", [s_msb("Treasure", t["msb_event"], t["part_entity"])])
        treasures.append(rec)
    key_items = [item_record(ctx, "goods", g) for g in (2010, 2012, 2016, 2011, 384)]
    estus = [item_record(ctx, "goods", g) for g in (200, 201)]
    rewards = {
        "oscar_gift_lots": [lot_record(ctx, 1082, "common 911 slot 8 on flag 11810590"),
                            lot_record(ctx, 1080, "common 911 slot 9 on flag 11810591")],
        "oscar_corpse_lot": lot_record(ctx, ctx.row("NpcParam", 6020)["itemLotId_1"], "NpcParam 6020 itemLotId_1"),
        "hollow_oscar_lot": lot_record(ctx, ctx.row("NpcParam", 6021)["itemLotId_1"], "NpcParam 6021 itemLotId_1"),
        "asylum_demon_lots": [lot_record(ctx, 2660, "common 970 slot 21 on flag 16"),
                              lot_record(ctx, 9000, "common 970 slot 21, 5 s later")],
        "stray_demon_lots": [lot_record(ctx, 9000, "common 970 slot 22 on flag 11810900"),
                             lot_record(ctx, 9030, "common 970 slot 22, 5 s later"),
                             lot_record(ctx, ctx.row("NpcParam", 223000)["itemLotId_1"], "NpcParam 223000 itemLotId_1")],
        "black_knight_lot": lot_record(ctx, 27907000, "11810850 slots 0/1 on death of 1810200 / 1810213"),
    }
    need(ctx.common, 911, "AwardItemLot", slot=8, item_lot=1082)
    need(ctx.common, 911, "AwardItemLot", slot=9, item_lot=1080)
    need(ctx.common, 970, "AwardItemLot", slot=21, item_lot=2660)
    need(ctx.common, 970, "AwardItemLot", slot=22, item_lot=9030)
    classes, trades = class_treasures(ctx), snuggly_trades(ctx)
    lots = [lot for t in treasures for lot in t["lots"]] + [lot for c in classes for lot in c["lots"]]
    lots += [t["reward_lot"] for t in trades if t["reward_lot"]]
    for v in rewards.values():
        lots += v if isinstance(v, list) else [v]
    for p in N.character_placements(ctx.msb):        # enemy and NPC drops (NpcParam item and humanity lots)
        npc = character_record(ctx, p, "enemy")["npc"] or {}
        for lot in npc.get("item_lots", []) + ([npc["humanityLotId"]] if npc.get("humanityLotId", 0) > 0 else []):
            lots.append(lot_record(ctx, lot))
    slots = [s for lot in lots for s in lot.get("slots", [])]
    slots += [s for lot in lots for row in lot.get("chain_lots", []) for s in row["slots"]]
    referenced = {(s["category"], s["item"]) for s in slots if s["item"]}
    referenced |= {(t["offer"]["category"], t["offer"]["id"]) for t in trades}
    catalog = [item_record(ctx, c, i) for c, i in sorted(referenced)]
    return {"key_items": key_items, "estus": estus, "doors": door_records(ctx), "treasures": treasures,
            "rewards": rewards, "class_treasures": classes, "snuggly_trades": trades, "item_catalog": catalog}


# --------------------------------------------------------------------------------------------
# Oscar

def character_record(ctx: Context, placement: dict, role: str) -> dict:
    npc = N.npc_facts(ctx.tables, placement["npc_param"])
    rec = {"role": role, **placement,
           "npc": npc, "think": N.think_facts(ctx.tables, placement["think_param"]),
           "provenance": prov("CONFIRMED", [s_msb("Character", placement["msb_part"], placement["entity"]),
                                            s_param("NpcParam", placement["npc_param"]),
                                            s_param("NpcThinkParam", placement["think_param"])],
                              rule="runtime_coords")}
    if placement["chara_init"]:
        init = N.chara_init_facts(ctx.tables, placement["chara_init"])
        init["equipment_items"] = {}
        for slot, item in init["equipment"].items():
            cat = "protector" if slot in ("equip_Helm", "equip_Armer", "equip_Gaunt", "equip_Leg") else \
                "accessory" if slot.startswith("equip_Accessory") else "weapon"
            init["equipment_items"][slot] = item_record(ctx, cat, item)
        rec["chara_init"] = init
        rec["provenance"]["sources"].append(s_param("CharaInitParam", placement["chara_init"]))
    return rec


def talk_record(ctx: Context, talk_id: int) -> dict:
    t = ctx.talk[talk_id]
    talk_param = ctx.tables["TalkParam"].rows
    states, conversations, dialogs, help_texts, labels = [], [], [], [], {}
    for sid, s in sorted(t.states.items()):
        states.append({"state": sid, "enter": [c.to_dict() for c in s.enter if c.name != "DebugEvent"],
                       "exit": [c.to_dict() for c in s.exit if c.name != "DebugEvent"],
                       "transitions": [{"to": tr.target, "kind": tr.condition if tr.condition in ("else", "always") else "test",
                                        "flags": [{"flag": f, "value": v} for f, v in tr.flags],
                                        "functions": tr.functions}
                                       for tr in s.transitions]})
        for c in s.enter:
            if c.name == "TalkToPlayer":
                start = int(c.args["talk_param_id"])
                rows = D.conversation_rows(talk_param, start)
                conversations.append({
                    "state": sid, "talk_param": start, "exists": bool(rows), "rule": "conversation_rows",
                    "rows": [{"row": r.row, "msg": text_ref("Conversation", r.msg_id), "voice_id": r.voice_id}
                             for r in rows],
                    "provenance": prov("CONFIRMED" if len(rows) == 1 else "INFERRED" if rows else "UNKNOWN",
                                       [s_esd(sid, talk_id)] + [s_param("TalkParam", r.row) for r in rows] +
                                       ([] if rows else [s_param("TalkParam", start)]),
                                       ["the start row is CONFIRMED (TalkToPlayer); the rows after it are grouped by the "
                                        "conversation_rows rule"] if len(rows) > 1 else
                                       [] if rows else ["TalkParam row missing: what the game plays here is not determinable from the files"],
                                       rule="conversation_rows" if len(rows) > 1 else None)})
            elif c.name == "OpenGenericDialog":
                dialogs.append({"state": sid, "text": text_ref("Event_text", int(c.args["text_id"])),
                                "args": {k: v for k, v in c.args.items() if k != "text_id"}})
            elif c.name == "DisplayOneLineHelp" and int(c.args["text_id"]) > 0:
                help_texts.append({"state": sid, "text": text_ref("Event_text", int(c.args["text_id"]))})
            elif c.name == "DebugEvent":
                labels[sid] = c.args["message"]
    starts = {c["talk_param"]: c["state"] for c in conversations}
    for c in conversations:
        inner = sorted(r["row"] for r in c["rows"][1:] if r["row"] in starts)
        if inner:
            c["contains_start_of"] = [{"talk_param": r, "state": starts[r]} for r in inner]
            c["provenance"]["assumptions"] = c["provenance"].get("assumptions", []) + [
                "the consecutive-row run contains the start row of another conversation, so where this "
                "conversation ends is UNKNOWN (the conversation_rows rule cannot decide it)"]
    reach = D.Graph.of(t).reachable(0)
    return {"talk_id": talk_id, "file": t.file, "entry": t.entry, "states": states, "conversations": conversations,
            "generic_dialogs": dialogs, "one_line_help": help_texts, "debug_label_states": sorted(labels),
            "unreachable_states": sorted(set(t.states) - reach),
            "provenance": prov("CONFIRMED", [s_esd(None, talk_id)],
                               ["transition conditions are given as the flags they test and the functions they call; "
                                "the full expressions and the developer debug labels (Japanese) are in the local output"])}


OSCAR_FLAGS = {  # flag: (alias, meaning, label of the meaning)
    1060: ("oscar_state_default", "Default state of the 1060..1074 range; common Preconstructor enables it when the "
                                  "whole range 1060..1089 is off", "CONFIRMED"),
    1061: ("oscar_state_hollow", "Set by 11810531 when 1073 and 11810000 are on; enables Hollow Oscar 6024", "CONFIRMED"),
    1062: ("oscar_state_hollow_killed", "Set by 11810532 when Hollow Oscar 6024 dies inside the Asylum", "CONFIRMED"),
    1072: ("oscar_state_1072", "Read by t181602 state 7 only (both branches go to state 8); never set in m18_01, common or the map's talk scripts (only cleared by the 1060..1074 range clears of 11810520 / 11810531 / 11810532)", "UNKNOWN"),
    1073: ("oscar_state_dead", "Set by 11810520 when Oscar 6023's HP reaches 0 (killed or scripted death)", "CONFIRMED"),
    1074: ("oscar_state_1074", "Read by t181602 state 6 (blocks talk); never set in m18_01, common or the map's talk scripts (only cleared by the 1060..1074 range clears of 11810520 / 11810531 / 11810532)", "UNKNOWN"),
    705: ("new_game_plus", "Set by the Preconstructor when NewGameCycle >= 1; selects the second-cycle talk branch", "INFERRED"),
    71810050: ("oscar_talk_first_done", "Set by t181602 state 11 after the first conversation", "CONFIRMED"),
    71810051: ("oscar_talk_accepted", "Set by t181602 state 19 (button result 1 of dialog 10020040)", "CONFIRMED"),
    71810052: ("oscar_talk_refused", "Set by t181602 state 22 (button result 0 or 2)", "CONFIRMED"),
    71810053: ("oscar_talk_finished", "Set by t181602 state 24 after the last conversation", "CONFIRMED"),
    11810590: ("oscar_gift_estus", "Set by t181602 state 18; common 911 slot 8 then awards lot 1082", "CONFIRMED"),
    11810591: ("oscar_gift_key", "Set by t181602 state 27; common 911 slot 9 then awards lot 1080", "CONFIRMED"),
    11810592: ("oscar_refused", "Set by t181602 state 22 together with 71810052", "CONFIRMED"),
    71020013: ("oscar_unknown_71020013", "Read by t181602 state 7 (both branches go to state 8); no writer in m18_01, common or the map's talk scripts", "UNKNOWN"),
    8326: ("oscar_humanity_registration", "Flag of HumanityRegistration(6023) in the Preconstructor", "UNKNOWN"),
}


def build_oscar(ctx: Context) -> dict:
    placements = {p["entity"]: p for p in N.character_placements(ctx.msb)}
    o, h = placements[OSCAR], placements[HOLLOW_OSCAR]
    if (o["model"], o["talk_id"], o["npc_param"]) != ("c0000", OSCAR_TALK, 6020) or h["npc_param"] != 6021:
        raise ExtractionError(f"Oscar placements changed: {o['model']} {o['talk_id']} {o['npc_param']} / {h['npc_param']}")
    ev, cm = ctx.ev, ctx.common
    # gifts: talk state sets the flag, the common event awards the lot
    gifts = []
    for flag, state, slot, lot in ((11810590, 18, 8, 1082), (11810591, 27, 9, 1080)):
        need_esd(ctx, state, "SetFlagState", flag=flag, state=1)
        aw = need(cm, 911, "AwardItemLot", slot=slot, item_lot=lot)
        wait = need(cm, 911, "FlagEnabled", slot=slot, flag=flag)
        gifts.append({"flag": flag, "set_in_talk_state": state, "awarded_by": {"script": "common", "event": 911, "slot": slot},
                      "lot": lot_record(ctx, lot), "once": "event 911 returns when the flag is already on",
                      "provenance": prov("CONFIRMED", [s_esd(state), s_ev(cm, 911, slot, wait), s_ev(cm, 911, slot, aw)],
                                         rule="lot_chain")})
    sp = need(ev, 11815010, "AddSpecialEffect", character=OSCAR, special_effect=5492)
    spe = ctx.row("SpEffectParam", 5492)
    # deaths and the hollow state
    d520 = need(ev, 11810520, "HealthRatio", slot=0, character=OSCAR)
    s520 = need(ev, 11810520, "EnableFlag", slot=0, flag=1073)
    k530 = need(ev, 11810530, "Kill", slot=0, character=OSCAR)
    r530 = [need(ev, 11810530, "CharacterInsideRegion", slot=0, region=r) for r in (1812121, 1812990)]
    g530 = [need(ev, 11810530, "FlagEnabled", slot=0, flag=f) for f in (1060, 11810590, 11810591, 11810592)]
    e531 = need(ev, 11810531, "EnableCharacter", slot=0, character=HOLLOW_OSCAR)
    f532 = need(ev, 11810532, "EnableFlag", slot=0, flag=1062)
    hostile = [i for i in ev.instances if i.event_id == 11810510]
    events = [
        {"event": 11810520, "slot": 0, "what": "Oscar's HP reaches 0: flags 1060..1074 off, 1073 on; on later loads "
                                               "(slot flag on) DropMandatoryTreasure(6023)",
         "provenance": prov("CONFIRMED", [s_ev(ev, 11810520, 0, d520), s_ev(ev, 11810520, 0, s520)], rule="slot_flag")},
        {"event": 11810530, "slot": 0, "what": "Scripted death: when 1060 is on, any of 11810590 / 11810591 / 11810592 "
                                               "is on and the player is in region 1812121 or 1812990, Kill(6023, award_souls)",
         "regions": [entity_record(ctx, 1812121), entity_record(ctx, 1812990)],
         "provenance": prov("CONFIRMED", [s_ev(ev, 11810530, 0, c) for c in [k530, *r530, *g530]])},
        {"event": 11810531, "slot": 0, "what": "When 1073 and 11810000 are on: range off, 1061 on, Hollow Oscar 6024 enabled",
         "provenance": prov("CONFIRMED", [s_ev(ev, 11810531, 0, e531)])},
        {"event": 11810532, "slot": 0, "what": "Hollow Oscar killed inside the Asylum (1061 on): range off, 1062 on; "
                                               "later loads DropMandatoryTreasure(6024)",
         "provenance": prov("CONFIRMED", [s_ev(ev, 11810532, 0, f532)])},
        {"event": 11815010, "what": "Once: SpEffect 5492 on Oscar, health bar hidden for 5 frames",
         "speffect_5492": {"changeHpRate": round(float(spe["changeHpRate"]), 3)},
         "provenance": prov("CONFIRMED", [s_ev(ev, 11815010, None, sp), s_param("SpEffectParam", 5492, "changeHpRate")],
                            ["changeHpRate 99.9 is INFERRED to leave Oscar near 0 HP (sign convention not stated)"])},
    ]
    combat = {
        "hostile_event_started": bool(hostile),
        "note": "Event 11810510 (turn a character hostile after it is hit below 90 % HP) is defined in m18_01 but "
                "never started, so no event makes Oscar hostile. The talk script reacts to being attacked "
                "(state 6 -> 1 -> 7 -> 8: ForceEndTalk, RemoveMyAggro). Oscar is not an encounter in these files.",
        "ai_script": N.ai_scripts(ctx.src, MAP).get(ctx.row("NpcThinkParam", 6020)["battleGoalID"]),
        "ai_behaviour": None,
        "provenance": prov("CONFIRMED", [s_ev(ev, 0), s_esd(6), s_esd(7), s_param("NpcThinkParam", 6020, "battleGoalID")],
                           ["ai_behaviour is UNKNOWN: the battle goal is compiled Lua 5.0 and the project has no decompiler"]),
    }
    flags = [{"flag": f, "alias": a, "meaning": m, "meaning_label": lab} for f, (a, m, lab) in sorted(OSCAR_FLAGS.items())]
    return {"characters": [character_record(ctx, o, "oscar"), character_record(ctx, h, "hollow_oscar")],
            "humanity_registration": {"character": OSCAR, "flag": 8326,
                                      "provenance": prov("CONFIRMED", [s_ev(ev, 50, None, need(ev, 50, "HumanityRegistration"))])},
            "talk": talk_record(ctx, OSCAR_TALK), "gifts": gifts, "events": events, "combat": combat, "flags": flags,
            "sequence": oscar_sequence()}


def oscar_sequence() -> dict:
    """Reading of t181602 (INFERRED from transitions and debug labels; the conditions are in `talk`)."""
    return {"label": "INFERRED", "basis": "t181602 state 6 entry gates (flag tests), the transitions of each state "
                                          "and the developer debug labels; every flag and talk row is in `talk`",
            "steps": [
        {"step": "first_talk", "states": [10, 11, 20], "talk_param": 12000000, "sets": [71810050],
         "then": "generic dialog 10020040: button 1 -> state 19 (accept), button 0 or 2 -> state 22 (refuse)"},
        {"step": "accept", "states": [19, 21, 18], "talk_param": 12000100, "sets": [71810051, 11810590],
         "then": "gift 1 (lot 1082 via common 911 slot 8) when the item menu (63) closes, then state 14"},
        {"step": "second_gift", "states": [14, 27], "talk_param": 12000120, "sets": [11810591],
         "then": "gift 2 (lot 1080 via common 911 slot 9), then state 28"},
        {"step": "farewell", "states": [28, 24], "talk_param": 12000140, "sets": [71810053]},
        {"step": "refuse", "states": [22, 23, 15], "talk_param": 12000200, "sets": [71810052, 11810592],
         "then": "no gift; later talks play 12000203 (state 12)"},
        {"step": "repeat_before_answer", "states": [26, 20], "talk_param": 12000009,
         "then": "TalkParam row 12000009 does not exist (12000005 has msgId 12000009); UNKNOWN what plays"},
        {"step": "dying_words", "states": [13], "talk_param": 12000300,
         "then": "when Oscar dies within 5 m before 1073 / 1061 / 1062 / 1074 are set"},
        {"step": "new_game_plus", "states": [29, 30], "talk_param": [12000500, 12000520], "requires": [705]},
    ]}


# --------------------------------------------------------------------------------------------
# Enemies

RETURN_EVENT = 11810350               # first-visit / return-visit split
EXIT_FLAG = 11810000                  # set by event 11810000 (exit cutscene to Firelink Shrine)
REFERENCE_TYPES = ("Character", "Object", "Region")


def visit_phases(ctx: Context) -> tuple[set, set, list]:
    """(first-visit characters, return-visit characters, sources) from event 11810350.

    The event disables the return-visit characters inside `if FlagDisabled(11810000):`, waits there for
    11810000 and then enables them; the statements after the `if` (disable the first-visit characters)
    therefore run only once 11810000 is on (DERIVED from the control flow)."""
    calls = ctx.ev.event(RETURN_EVENT).calls
    guarded = lambda c: any(str(EXIT_FLAG) in g for g in c.guards)
    ret = {c.args["character"] for c in E.find(calls, "EnableCharacter") if guarded(c)}
    ret_off = {c.args["character"] for c in E.find(calls, "DisableCharacter") if guarded(c)}
    first = {c.args["character"] for c in E.find(calls, "DisableCharacter") if not c.guards}
    wait = E.find(calls, "FlagEnabled", True, flag=EXIT_FLAG)
    if not ret or ret != ret_off or not first or ret & first or not wait:
        raise ExtractionError("event 11810350 no longer splits characters into first and return visits")
    return first, ret, [s_ev(ctx.ev, RETURN_EVENT, None, wait[0])]


def object_phases(ctx: Context) -> dict[int, str]:
    calls = ctx.ev.event(RETURN_EVENT).calls
    out = {}
    for c in E.find(calls, "EnableTreasure"):
        out[c.args["obj"]] = "return_visit"
    for c in E.find(calls, "DisableObject"):
        if not c.guards:
            out[c.args["obj"]] = "first_visit"
    return out


def missing_references(ctx: Context) -> list[dict]:
    """Characters, objects and regions the map script names that the MSB does not contain."""
    seen, out = {}, []
    started = {i.event_id for i in ctx.ev.instances}
    for eid, ev in sorted(ctx.ev.events.items()):
        insts = ctx.ev.instances_of(eid)
        call_sets = [(None, ev.calls)] if not insts else [(i.slot, ctx.ev.resolved(i)) for i in insts]
        for slot, calls in call_sets:
            for c in calls:
                for k, v in c.args.items():
                    t = c.types.get(k, "")
                    if not isinstance(v, int) or v <= 10000 or not any(r in t for r in REFERENCE_TYPES):
                        continue
                    if v not in seen:
                        seen[v] = ctx.msb_entry(v) is not None
                    if not seen[v]:
                        out.append({"entity": v, "event": eid, "slot": slot, "instruction": c.name, "argument": k,
                                    "event_started": eid in started or eid in (0, 50),
                                    "provenance": prov("CONFIRMED", [s_ev(ctx.ev, eid, slot, c), {"file": MSB_FILE,
                                                       "record": f"entity {v}", "note": "not in the MSB"}])})
    return out


def game_area_record(ctx: Context, area_id: int) -> dict:
    """GameAreaParam row that KillBoss(area_id) names: the souls awarded for the area boss."""
    r = ctx.row("GameAreaParam", area_id)
    return {"id": area_id, "bonusSoul_single": r["bonusSoul_single"], "bonusSoul_multi": r["bonusSoul_multi"],
            "provenance": prov("CONFIRMED", [s_param("GameAreaParam", area_id, "bonusSoul_single", "bonusSoul_multi")])}


def build_enemies(ctx: Context) -> dict:
    first, ret, phase_src = visit_phases(ctx)
    ai = N.ai_scripts(ctx.src, MAP)
    placements = N.character_placements(ctx.msb)
    chars, lots, variants, models = [], {}, {}, {}
    for p in placements:
        ent = p["entity"]
        if ent in (OSCAR, HOLLOW_OSCAR):
            continue
        role = "talk_dummy" if p["model"] == "c1000" else "boss" if ent in (ASYLUM_DEMON, STRAY_DEMON) else "enemy"
        rec = character_record(ctx, p, role)
        npc = rec["npc"] or {}
        rec["phase"] = "first_visit" if ent in first else "return_visit" if ent in ret else "always"
        if ent == STRAY_DEMON:
            rec["game_area_param"] = game_area_record(ctx, STRAY_DEMON)
        rec["phase_provenance"] = prov("DERIVED" if ent in first | ret else "CONFIRMED", phase_src,
                                       [] if ent in first | ret else ["no event enables or disables it by visit"])
        name_id = npc.get("nameId", -1)
        rec["name"] = text_ref("NPC_name", name_id) if name_id and name_id > 0 else None
        goal = (rec["think"] or {}).get("battleGoalID")
        rec["ai_script"] = ai.get(goal) if goal else None
        for lot in npc.get("item_lots", []) + ([npc["humanityLotId"]] if npc.get("humanityLotId", 0) > 0 else []):
            lots.setdefault(str(lot), lot_record(ctx, lot))
        if role == "enemy" or ent == STRAY_DEMON:
            key = f"{p['model']}/{npc.get('behaviorVariationId')}"
            if key not in models:
                try:
                    models[key] = N.tae_attack_windows(ctx.src, p["model"], ctx.tables, npc.get("behaviorVariationId"))
                    models[key]["provenance"] = prov("CONFIRMED", [{"file": models[key]["file"], "record": models[key]["tae_entry"]}],
                                                     ["behaviour rows: BehaviorParam rows whose variationId equals the "
                                                      "NpcParam behaviorVariationId (combat_data rule)"])
                except (FileNotFoundError, StopIteration, KeyError) as e:
                    models[key] = {"error": f"{type(e).__name__}: {e}"}
            rec["tae"] = key
        if role != "talk_dummy":
            v = variants.setdefault(p["npc_param"], {"npc_param": p["npc_param"], "model": p["model"], "entities": [],
                                                     "think_params": [], "hp": npc.get("hp"), "souls": npc.get("getSoul"),
                                                     "display_mask": npc.get("display_mask"),
                                                     "behavior_variation": npc.get("behaviorVariationId"),
                                                     "item_lots": npc.get("item_lots", []),
                                                     "humanity_lot": npc.get("humanityLotId"),
                                                     "provenance": prov("CONFIRMED", [s_param("NpcParam", p["npc_param"])])})
            v["entities"].append(ent)
            if p["think_param"] not in v["think_params"]:
                v["think_params"].append(p["think_param"])
        chars.append(rec)
    ev = ctx.ev
    events = []
    for inst in ev.instances_of(11810850):
        aw = need(ev, 11810850, "AwardItemLot", slot=inst.slot)
        events.append({"event": 11810850, "slot": inst.slot, "character": inst.args["character"],
                       "what": "On death: AwardItemLot (host only); later loads disable and kill the character "
                               "(slot flag on)", "item_lot": inst.args["item_lot"],
                       "provenance": prov("CONFIRMED", [s_ev(ev, 11810850, inst.slot, aw)], rule="slot_flag")})
    inv = need(ev, 11810320, "EnableInvincibility")
    events.append({"event": 11810320, "character": STRAY_DEMON,
                   "what": "Before 11810000: invincible and AICommand 10; after 11810000: vulnerable, AICommand -1",
                   "provenance": prov("CONFIRMED", [s_ev(ev, 11810320, None, inv)],
                                      ["what AI command 10 does is in the compiled Lua battle goal (UNKNOWN)"])})
    started = {i.event_id for i in ev.instances}
    for eid, what in ((11815382, "Fight start when the player is in region 1812896; boss health bar name 2231"),
                      (11810900, "On death: KillBoss(1810810), fog 1811890 off, ladder 1811141 registered"),
                      (11815384, "BGM 1813801 after 16 and 11815382 when the player is in region 1812890"),
                      (11815380, "Fog entry for the Stray Demon (regions 1812898 / 1812897)")):
        inst = [i for i in ev.instances if i.event_id == eid]
        events.append({"event": eid, "character": STRAY_DEMON, "what": what, "started": bool(inst),
                       "started_when": [list(i.guards) for i in inst] if inst else None,
                       "provenance": prov("CONFIRMED", [s_ev(ev, eid)])})
    ghost = need(ev, 11815090, "EnableCharacter", character=1810900)
    events.append({"event": 11815090, "character": 1810900,
                   "what": "After 11810000, enabled while world tendency (BlackWorldTendency) > 50; killed when <= 50",
                   "in_msb": ctx.msb_entry(1810900) is not None, "started": 11815090 in started,
                   "provenance": prov("CONFIRMED", [s_ev(ev, 11815090, None, ghost)])})
    return {"characters": chars, "variants": [variants[k] for k in sorted(variants)], "lots": lots,
            "models": models, "events": events, "missing_references": missing_references(ctx),
            "phase_rule": {"event": RETURN_EVENT, "first_visit": sorted(first), "return_visit": sorted(ret),
                           "provenance": prov("DERIVED", phase_src, ["control flow of event 11810350 (see visit_phases)"])}}


# --------------------------------------------------------------------------------------------
# Bonfires, respawn, Estus

def build_bonfires(ctx: Context) -> dict:
    ev = ctx.ev
    placements = {p["entity"]: p for p in N.character_placements(ctx.msb)}
    bonfires = []
    for c in E.find(ev.event(0).calls, "RegisterBonfire"):
        obj = c.args["obj"]
        suffix = obj - 1811000
        talk_ent, spawn = 1810000 + suffix, 1812000 + suffix
        dummy = placements.get(talk_ent)
        bonfires.append({
            "object": entity_record(ctx, obj), "bonfire_flag": c.args["bonfire_flag"],
            "reaction_distance": c.args["reaction_distance"],
            "talk_character": {"entity": talk_ent, "model": dummy["model"] if dummy else None,
                               "talk_id": dummy["talk_id"] if dummy else None,
                               "position_runtime": dummy["position_runtime"] if dummy else None},
            "spawn_point": entity_record(ctx, spawn),
            "provenance": prov("CONFIRMED", [s_ev(ev, 0, None, c), s_msb("Character", dummy["msb_part"], talk_ent) if dummy else
                                             {"file": MSB_FILE, "record": f"entity {talk_ent}", "note": "missing"}],
                               ["talk character and spawn point are paired with the bonfire by entity suffix",
                                "what bonfire_flag records (lit state) is engine behaviour: INFERRED"],
                               rule="bonfire_spawn")})
    from .asylum_progression import flag_index      # imports this module
    writers = flag_index(ctx)
    menu_state, menu = None, []
    for sid, cmd in ctx.talk[181000].commands("AddTalkListData"):
        menu_state = sid
        tid = int(cmd.args["menu_text_id"])
        flag = int(cmd.args["required_flag"])
        setters = [{k: w[k] for k in ("script", "event", "slot")} for w in writers.get(flag, {}).get("writers", [])
                   if w["value"]] if flag >= 0 else []
        menu.append({"menu_index": cmd.args["menu_index"], "text": text_ref(ctx.text_table(tid) or "UNKNOWN", tid),
                     "required_flag": None if flag < 0 else flag,
                     "available_in_asylum": "always" if flag < 0 else "after_11810000" if flag == EXIT_FLAG else
                                            "when_flag_set" if setters else
                                            "no writer in m18_01, common or the map's talk scripts",
                     "flag_set_by": setters})
    same = (ctx.talk[181001].esp.replace("181001", "181000") == ctx.talk[181000].esp)
    respawns = []
    for eid, e in sorted(ev.events.items()):
        for c in E.find(e.calls, "SetRespawnPoint"):
            respawns.append({"event": eid, "respawn_point": entity_record(ctx, c.args["respawn_point"]),
                             "guards": list(c.guards), "provenance": prov("CONFIRMED", [s_ev(ev, eid, None, c)])})
    opening = need(ev, 0, "PlayCutscene", cutscene_id=180101)
    restart = sorted(eid for eid, e in ev.events.items() if e.rest == "RestartOnRest")
    estus = [item_record(ctx, "goods", g) for g in (200, 201)]
    return {
        "bonfires": bonfires,
        "bonfire_talk": {"talk_id": 181000, "second_bonfire_talk": 181001, "identical_scripts": same,
                         "menu_state": menu_state, "menu": menu,
                         "provenance": prov("CONFIRMED", [s_esd(menu_state, 181000), s_esd(None, 181001)],
                                            ["menu meanings are referenced by text id only"])},
        "bonfire_talk_script": talk_record(ctx, 181000),
        "start": {"opening_cutscene": 180101, "move_to_region": entity_record(ctx, opening.args["move_to_region"]),
                  "flag": 11810002, "spawn_point": entity_record(ctx, 1812900), "game_start_region": entity_record(ctx, 1812100),
                  "provenance": prov("CONFIRMED", [s_ev(ev, 0, None, opening),
                                                   s_ev(ev, 0, None, need(ev, 0, "EnableFlag", flag=11810002))])},
        "respawn_points": respawns,
        "restart_on_rest_events": restart,
        "rest_semantics": prov("INFERRED", [s_ev(ev, e) for e in restart[:1]],
                               ["the files mark events RestartOnRest / ContinueOnRest; what resting or dying does at "
                                "runtime (HP, Estus refill, enemy respawn, event restart) is engine behaviour that "
                                "these files do not encode"]),
        "estus": estus,
        "estus_source": {"lot": 1082, "talk_flag": 11810590, "common_event": 911, "slot": 8,
                         "provenance": prov("CONFIRMED", [s_ev(ctx.common, 911, 8, need(ctx.common, 911, "AwardItemLot", slot=8, item_lot=1082))])},
        "death": {"bloodstain_and_soul_loss": None,
                  "provenance": prov("UNKNOWN", [], ["no map or common event handles player death or dropped souls; "
                                                     "engine behaviour"])},
    }


# --------------------------------------------------------------------------------------------
# Asylum Demon

BOSS_EVENTS = {
    11810310: "Boss entrance: standby 9000 at region 1812305 until the player enters 1812996; then 11810314, "
              "SpEffect 4160, animation 9060, nest 1812300, fog 1811990 and VFX 1811991 on",
    11810311: "First encounter starts (player in 1812996, 16 / 11815390 / 11810315 off): 11810315 on, 11810112 off, "
              "front gate 1811111 animation 3, side door 1811115 animation 1",
    11810312: "Escape: 11810315 on and the player stands on collision 1813120: 11810315 off, 11810312 on, front gate "
              "activation off, respawn 1812961, save, collision 1813121 on while door 1811115 plays animation 3",
    11810313: "After the escape (11810312) and with 61810105 on: action button 10010400 at the front gate 1811111",
    11815390: "Fog entry from the balcony side (action button 10010403 at region 1812998 through fog 1811990): boss moved "
              "to 1812301, player animation 7410, side door 1811115 animation 3, front gate animation 3 if 11810112",
    11815392: "Boss AI on when the player enters 1812996 (before 11810310), 1812990 (after) or 11815393 is on; with 16 "
              "on the boss is disabled and killed",
    11815393: "Boss battle start notice when the player is in 1812996 or 1812350 (16 off)",
    11815394: "BGM 1813800 and boss health bar (name 2232) when 11810310 and 11815392 are on and the player is in "
              "1812990 or 1812350",
    11815395: "BGM and health bar off when the player leaves 1812990 (not through the fog) or the boss dies",
    11810001: "Defeat: HP <= 0, then CharacterDead: flag 16, KillBoss(1810800), fog and VFX off, front gate animation 1, "
              "side door animation 1 if 11810312, front gate activation off",
    11810300: "Reward routing: at first load 50000081, 50001661 and 11810301 on; if the boss dies while 16 and 11810090 "
              "are off, 50000081 and 50001661 off and 50001660 on",
}
BOSS_CHECKS = {  # event: [(instruction, args)] each must exist
    11810310: [("SetStandbyAnimationSettings", {"standby_animation": 9000}),
               ("ForceAnimation", {"entity": ASYLUM_DEMON, "animation_id": 9060}),
               ("CharacterInsideRegion", {"region": 1812996}), ("EnableFlag", {"flag": 11810314}),
               ("SetNest", {"region": 1812300}), ("EnableObject", {"obj": 1811990})],
    11810311: [("EnableFlag", {"flag": 11810315}), ("DisableFlag", {"flag": 11810112})],
    11810312: [("PlayerStandingOnCollision", {"collision": 1813120}), ("EnableFlag", {"flag": 11810312}),
               ("SetRespawnPoint", {"respawn_point": 1812961})],
    11810313: [("FlagEnabled", {"flag": 61810105})],
    11815390: [("ActionButton", {"prompt_text": 10010403, "anchor_entity": 1812998})],
    11815392: [("EnableAI", {})],
    11815393: [("NotifyBossBattleStart", {})],
    11815394: [("EnableBossHealthBar", {"name": 2232}), ("EnableSoundEvent", {"sound_id": 1813800})],
    11815395: [("DisableBossHealthBar", {"name": 2232})],
    11810001: [("CharacterDead", {}), ("EnableFlag", {"flag": 16}), ("KillBoss", {"game_area_param_id": ASYLUM_DEMON})],
    11810300: [("EnableFlag", {"flag": 50001660}), ("DisableFlag", {"flag": 50000081}), ("DisableFlag", {"flag": 50001661}),
               ("FlagDisabled", {"flag": 11810090})],
}


def build_boss(ctx: Context) -> dict:
    ev = ctx.ev
    p = {x["entity"]: x for x in N.character_placements(ctx.msb)}[ASYLUM_DEMON]
    npc = N.npc_facts(ctx.tables, p["npc_param"])
    tae = N.tae_attack_windows(ctx.src, p["model"], ctx.tables, npc["behaviorVariationId"])
    events = []
    for eid, what in BOSS_EVENTS.items():
        srcs = []
        for name, args in BOSS_CHECKS[eid]:
            hits = E.find(ev.event(eid).calls, name, **args)
            if not hits:
                raise ExtractionError(f"event {eid}: no {name}({args})")
            srcs.append(s_ev(ev, eid, None, hits[0]))
        inst = ev.instances_of(eid)
        events.append({"event": eid, "rest": ev.event(eid).rest, "what": what,
                       "started": bool(inst), "started_when": [list(i.guards) for i in inst] if inst else None,
                       "provenance": prov("CONFIRMED", srcs)})
    clips, windows = set(tae["clips"]), tae["attack_windows"]
    death_refs = [eid for eid, e in ev.events.items() for c in e.calls
                  if c.name == "ForceAnimation" and c.args.get("entity") == ASYLUM_DEMON
                  and c.args.get("animation_id") in (2200, 2250)]
    verified = {
        "model_c2232": {"value": p["model"], "ok": p["model"] == "c2232", "source": s_msb("Character", p["msb_part"], ASYLUM_DEMON)},
        "hp_813": {"value": npc["hp"], "ok": npc["hp"] == 813, "source": s_param("NpcParam", p["npc_param"], "hp")},
        "standby_9000": {"value": 9000, "ok": 9000 in clips, "source": events[0]["provenance"]["sources"][0]},
        "entrance_9060": {"value": 9060, "ok": 9060 in clips, "source": events[0]["provenance"]["sources"][1]},
        "attack_3000": {"value": windows.get(3000), "ok": bool(windows.get(3000)), "source": {"file": tae["file"], "record": "animation 3000"}},
        "attack_3008": {"value": windows.get(3008), "ok": bool(windows.get(3008)), "source": {"file": tae["file"], "record": "animation 3008"}},
        "death_2200": {"value": 2200, "ok": 2200 in clips, "label": "INFERRED",
                       "note": "the clip exists; no event plays it (events referencing 2200/2250: %s); its use as the "
                               "death animation is a reading of the id" % (death_refs or "none")},
        "dead_pose_2250": {"value": 2250, "ok": 2250 in clips, "label": "INFERRED", "note": "clip exists; not referenced by events"},
        "completion_flag_16": {"value": 16, "ok": True, "source": events[[e["event"] for e in events].index(11810001)]["provenance"]["sources"][1]},
    }
    if not all(v["ok"] for v in verified.values()):
        raise ExtractionError(f"boss verification failed: {[k for k, v in verified.items() if not v['ok']]}")
    restore = []
    for c in ev.event(0).calls:
        if any(str(x) in " ".join(c.guards) for x in (11810312, 16, 61810105)) and not c.in_condition and c.name != "<return>":
            restore.append({"instruction": c.name, "args": c.args, "guards": list(c.guards), "evs_line": c.line})
    objects = [entity_record(ctx, e) for e in (1811111, 1811115, 1811110, 1811990, 1812305, 1812300, 1812301, 1812996,
                                               1812990, 1812350, 1812998, 1812997, 1813120, 1813121, 1812400)]
    return {
        "boss": {**character_record(ctx, p, "boss"), "name": text_ref("NPC_name", 2232),
                 "game_area_param": game_area_record(ctx, ASYLUM_DEMON)},
        "verified_ids": verified,
        "events": events,
        "constructor_state_restore": {"statements": restore, "provenance": prov("CONFIRMED", [s_ev(ev, 0)])},
        "objects": objects,
        "tae": tae,
        "rewards": {"on_flag_16": [lot_record(ctx, 2660, "common 970 slot 21"), lot_record(ctx, 9000, "common 970 slot 21, 5 s later")],
                    "npc_lot": lot_record(ctx, npc["item_lots"][0], "NpcParam 223200 itemLotId_1") if npc["item_lots"] else None,
                    "routing": "11810300: first-encounter kill (16 and 11810090 off) clears 50000081 / 50001661 and sets "
                               "50001660, so lot 2660 skips the key row and gives row 2661 (weapon 852000), and "
                               "Oscar's lot 1080 chain gives row 1081 (Big Pilgrim's Key)",
                    "routing_label": "INFERRED",
                    "provenance": prov("CONFIRMED", [s_ev(ctx.common, 970, 21, need(ctx.common, 970, "AwardItemLot", slot=21, item_lot=2660)),
                                                     s_ev(ev, 11810300)], rule="lot_chain")},
    }


# --------------------------------------------------------------------------------------------
# Level exit

def build_exit(ctx: Context) -> dict:
    ev = ctx.ev
    oa, pid, rule = obj_act_of(ctx, 1811110)
    req = I.obj_act(ctx.tables, pid)
    act = need(ev, 11810110, "ObjectActivated", obj_act_id=11810110)
    region = need(ev, EXIT_FLAG, "CharacterInsideRegion", region=1812000)
    cut1 = need(ev, EXIT_FLAG, "PlayCutscene", cutscene_id=180125)
    cut2 = need(ev, EXIT_FLAG, "PlayCutscene", cutscene_id=100225)
    flag = need(ev, EXIT_FLAG, "EnableFlag", flag=EXIT_FLAG)
    resp = need(ev, EXIT_FLAG, "SetRespawnPoint", respawn_point=1022960)
    nest = need(ev, 11810150, "ActionButton", prompt_text=10010506, anchor_entity=1812001)
    after = []
    for eid, what in ((RETURN_EVENT, "return-visit characters and the Peculiar Doll treasure (1811650) enabled; "
                                     "first-visit characters and the cell key corpse (1811600) disabled; 11810211 off"),
                      (11810220, "floor collapse at region 1812400 (hall) becomes possible"),
                      (11810531, "Hollow Oscar 6024 enabled if Oscar died (1073)"),
                      (11810320, "Stray Demon 1810810 loses invincibility"),
                      (11815090, "would enable character 1810900 while BlackWorldTendency > 50; the event is never "
                                 "started and 1810900 is not in the MSB, so it has no effect"),
                      (11810150, "crow nest object 1811300 enabled; action button at 1812001 returns to Firelink Shrine"),
                      (0, "Stray Demon fight events start on load only when 11810000 is on")):
        hits = [c for c in ev.event(eid).calls if EXIT_FLAG in c.args.values() or str(EXIT_FLAG) in " ".join(c.guards)]
        if not hits:
            raise ExtractionError(f"event {eid} does not read 11810000")
        after.append({"event": eid, "effect": what,
                      "started": eid == 0 or any(i.event_id == eid for i in ev.instances),
                      "provenance": prov("CONFIRMED", [s_ev(ev, eid, None, hits[0])])})
    return {
        "exit_door": {"object": entity_record(ctx, 1811110), "obj_act_id": 11810110, "obj_act_param": pid,
                      "requirement": req["requires"], "pass_flag": req["spQualifiedPassEventFlag"] or None,
                      "prompt": text_ref("Event_text", req["actionEnableMsgId"]),
                      "failed_message": text_ref("Event_text", req["actionFailedMsgId"]) if req["actionFailedMsgId"] > 0 else None,
                      "after_open_dialog": text_ref("Event_text", 10010870), "opened_flag": 11810110,
                      "on_reload": "activation disabled, EndOfAnimation(1811110, 1)",
                      "provenance": prov("CONFIRMED", [s_ev(ev, 11810110, None, act), s_msb("ObjAct", oa.name),
                                                       s_param("ObjActParam", pid)], rule=rule)},
        "exit_trigger": {"event": EXIT_FLAG, "region": entity_record(ctx, 1812000),
                         "sequence": [{"cutscene": 180125}, {"cutscene": 100225, "game_map": "FIRELINK_SHRINE",
                                                             "move_to_region": 1022100},
                                      {"enable_flag": EXIT_FLAG}, {"respawn_point": 1022960}, {"save": True},
                                      {"achievement": 28}],
                         "boss_backread": "DisableBackread(1810800) before the cutscenes; re-enabled if 16 is off",
                         "requires_boss_defeat_in_event": False,
                         "provenance": prov("CONFIRMED", [s_ev(ev, EXIT_FLAG, None, c) for c in (region, cut1, cut2, flag, resp)],
                                            ["the event itself does not test flag 16; reaching region 1812000 through "
                                             "door 1811110 is a reading of the map layout (INFERRED, see progression areas)"])},
        "return_nest": {"event": 11810150, "region": entity_record(ctx, 1812001), "object": entity_record(ctx, 1811300),
                        "requires": [EXIT_FLAG], "cutscenes": [180126, 100226], "move_to_region": 1022121,
                        "scope": "out of scope (travel to Firelink Shrine)",
                        "provenance": prov("CONFIRMED", [s_ev(ev, 11810150, None, nest)])},
        "after_exit": after,
        "out_of_scope": ["Firelink Shrine (m10_02) regions 1022100, 1022121 and respawn 1022960 are not in this MSB"],
    }
