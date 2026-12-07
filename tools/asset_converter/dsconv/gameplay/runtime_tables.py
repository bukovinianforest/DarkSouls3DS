"""Compact C++ tables for the Undead Asylum gameplay runtime, generated from the committed datasets.

    python -m dsconv.gameplay.runtime_tables [--data DIR] [--out FILE] [--check]

Reads data/gameplay/asylum/*.json (ids, flags, numbers and positions; no game text) and writes
src/gameplay/progression/asylum_source_tables.h. The runtime never parses JSON: it includes the
header. --check compares the generated text with the file (exit 1 on a difference).

Regions use the MSB box convention measured against the converted collision (docs/reports/
complete-undead-asylum-gameplay.md, "Region anchoring"): the box is centred on the translate in X
and Z and extends upward by its height from the translate (base anchoring, DERIVED). Only Y
rotations that are multiples of 90 degrees are representable; anything else is an error.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[4]
DATA = REPO / "data" / "gameplay" / "asylum"
OUT = REPO / "src" / "gameplay" / "progression" / "asylum_source_tables.h"
INPUTS = ("progression", "items", "bonfires", "enemies", "asylum_demon_events", "level_exit", "oscar")
CATEGORY = {"weapon": "Weapon", "protector": "Protector", "accessory": "Accessory", "goods": "Goods"}


class TableError(ValueError):
    pass


def _walk(o):
    if isinstance(o, dict):
        yield o
        for v in o.values():
            yield from _walk(v)
    elif isinstance(o, list):
        for v in o:
            yield from _walk(v)


def regions(data: dict[str, dict]) -> list[dict]:
    found: dict[int, dict] = {}
    for name in INPUTS:
        for rec in _walk(data[name]):
            if rec.get("msb_type") != "Region" or "entity" not in rec or "shape" not in rec:
                continue
            key = {k: rec.get(k) for k in ("position_runtime", "shape", "rotation_msb")}
            prev = found.setdefault(rec["entity"], key)
            if prev != key:
                raise TableError(f"region {rec['entity']}: conflicting records")
    out = []
    for entity in sorted(found):
        rec = found[entity]
        (kind, dims), = rec["shape"].items()
        rot = rec.get("rotation_msb") or [0.0, 0.0, 0.0]
        # A 0.1 m anchor (spawn and move target) is a point: its yaw orients the character, not a volume.
        anchor = kind == "box" and dims["width"] <= 0.1 and dims["depth"] <= 0.1
        if not anchor and (rot[0] or rot[2] or rot[1] % 90):
            raise TableError(f"region {entity}: rotation {rot} is not a multiple of 90 degrees about Y")
        x, y, z = rec["position_runtime"]
        r = {"entity": entity, "x": x, "y": y, "z": z, "yaw": rot[1]}
        if kind == "box":
            w, d = dims["width"], dims["depth"]
            if not anchor and rot[1] % 180:
                w, d = d, w
            r.update(shape="Box", hx=w / 2, hz=d / 2, height=dims["height"], radius=0.0)
        elif kind == "sphere":
            r.update(shape="Sphere", hx=0.0, hz=0.0, height=0.0, radius=dims["radius"])
        else:
            raise TableError(f"region {entity}: unsupported shape {kind}")
        out.append(r)
    return out


def objects(data: dict[str, dict]) -> list[dict]:
    found: dict[int, list] = {}
    for name in INPUTS:
        for rec in _walk(data[name]):
            if rec.get("msb_type") != "Object" or "position_runtime" not in rec:
                continue
            prev = found.setdefault(rec["entity"], rec["position_runtime"])
            if prev != rec["position_runtime"]:
                raise TableError(f"object {rec['entity']}: conflicting positions")
    return [{"entity": e, "pos": found[e]} for e in sorted(found)]


def _text_id(ref) -> int:
    return int(ref["id"]) if isinstance(ref, dict) and ref.get("fmg") == "Event_text" else 0


def _flag(v) -> int:
    return 0 if v in (None, -1) else int(v)


def lot_rows(data: dict[str, dict]) -> list[dict]:
    """Every awardable lot row: progression lot chains, the boss reward, MSB and class treasures."""
    rows: dict[int, dict] = {}

    def add(lot: int, flag, items, nxt: int):
        row = {"lot": lot, "flag": _flag(flag), "items": [tuple(i) for i in items], "next": nxt}
        prev = rows.setdefault(lot, row)
        if prev != row:
            # A lot seen standalone and as part of a chain: keep the chain link.
            if (prev["lot"], prev["flag"], prev["items"]) != (row["lot"], row["flag"], row["items"]):
                raise TableError(f"lot {lot}: conflicting rows {prev} / {row}")
            prev["next"] = prev["next"] or row["next"]

    for entry in data["progression"]["lots"].values():
        chain = [c for c in entry["chain"] if c.get("exists")]
        for i, c in enumerate(chain):
            add(c["lot"], c["flag"], [(cat, item, n) for cat, item, n in c["items"]],
                chain[i + 1]["lot"] if i + 1 < len(chain) else 0)

    def slot_items(lot):
        return [(s["category"], s["item"], s["count"]) for s in lot.get("slots", [])]

    for t in data["items"]["treasures"]:
        for lot in t["lots"]:
            if lot.get("exists"):
                add(lot["lot"], lot.get("get_item_flag"), slot_items(lot), 0)
    for c in data["items"]["class_treasures"]:
        lots = [lot for lot in c["lots"] if lot.get("exists", True)]
        objects = len(c["treasure_objects"])
        for i, lot in enumerate(lots):
            # A class with more lots than treasure objects: the MSB treasure of the last object
            # holds both lots (bow and arrows), so the extra lot is awarded as its chain row.
            nxt = lots[i + 1]["lot"] if objects <= i + 1 < len(lots) else 0
            add(lot["lot"], lot.get("get_item_flag"), slot_items(lot), nxt)
    for item in rows.values():
        for cat, _, n in item["items"]:
            if cat not in CATEGORY:
                raise TableError(f"lot {item['lot']}: category {cat}")
            if not 0 < n < 65536:
                raise TableError(f"lot {item['lot']}: count {n}")
    for row in rows.values():
        if row["next"] and row["next"] not in rows:
            raise TableError(f"lot {row['lot']}: chain to missing lot {row['next']}")
    return [rows[k] for k in sorted(rows)]


def doors(data: dict[str, dict]) -> list[dict]:
    out = []
    kinds = {"goods": "Goods", "speffect": "SpEffect"}
    for d in data["items"]["doors"]:
        req = d["requirement"] or {}
        out.append({"object": d["object"]["entity"], "obj_act": d["obj_act_id"],
                    "obj_act_flag": _flag((d.get("msb_obj_act") or {}).get("obj_act_flag")),
                    "kind": kinds.get(req.get("kind"), "None"), "id": int(req.get("id") or 0),
                    "constructor_disables": bool(d["constructor_disables_activation"]),
                    "anim": int(d.get("player_animation") or 0), "dialog": _text_id(d.get("after_open_dialog"))})
    e = data["level_exit"]["exit_door"]
    req = e["requirement"]
    out.append({"object": e["object"]["entity"], "obj_act": e["obj_act_id"], "obj_act_flag": 0,
                "kind": kinds[req["kind"]], "id": int(req["id"]), "constructor_disables": False,
                # The player clip comes from ObjActParam (the door model's OACT), not this dataset.
                "anim": int(e.get("player_animation") or 0), "dialog": _text_id(e.get("after_open_dialog"))})
    return sorted(out, key=lambda r: r["object"])


def bonfires(data: dict[str, dict]) -> list[dict]:
    out = []
    for b in data["bonfires"]["bonfires"]:
        x, y, z = b["object"]["position_runtime"]
        out.append({"object": b["object"]["entity"], "flag": int(b["bonfire_flag"]),
                    "spawn": b["spawn_point"]["entity"], "x": x, "y": y, "z": z})
    return out


def visit_lists(data: dict[str, dict]) -> tuple[list[int], list[int]]:
    rule = data["enemies"]["phase_rule"]
    return sorted(rule["first_visit"]), sorted(rule["return_visit"])


def class_treasures(data: dict[str, dict]) -> list[dict]:
    out = []
    for c in data["items"]["class_treasures"]:
        lots = [lot["lot"] for lot in c["lots"]]
        objs = c["treasure_objects"]
        for i, obj in enumerate(objs):
            out.append({"class_type": c["class_type"], "object": obj, "lot": lots[i] if i < len(lots) else 0})
    return out


def _f(v: float) -> str:
    s = f"{float(v):.3f}".rstrip("0")
    return (s + "0" if s.endswith(".") else s) + "f"


def render(data: dict[str, dict], digests: dict[str, str]) -> str:
    L = []
    w = L.append
    w("// GENERATED by tools/asset_converter/dsconv/gameplay/runtime_tables.py from")
    w("// data/gameplay/asylum/*.json. Do not edit; regenerate with")
    w("//   python -m dsconv.gameplay.runtime_tables")
    w("// Inputs (sha256, first 16 hex digits):")
    for name in INPUTS:
        w(f"//   {name}.json {digests[name]}")
    w("#pragma once")
    w("")
    w("#include <cstdint>")
    w("")
    w("namespace ds::gameplay::asylum_source {")
    w("")
    w("// MSB entity -> NpcParam.getSoul, with GameAreaParam bonus for the boss.")
    w("struct SoulReward { uint32_t entity, souls; };")
    w("constexpr SoulReward kSoulRewards[] = {")
    for c in sorted(data["enemies"]["characters"], key=lambda c: c["entity"]):
        if c["entity"] > 0:
            w(f"    {{{c['entity']}, {c['npc']['getSoul']}}},")
    w("};")
    w(f"constexpr uint32_t kAsylumDemonSouls = {data['asylum_demon_events']['boss']['game_area_param']['bonusSoul_single']};")
    w("")
    w("// Source first-visit c2500 bindings; variant is NpcParam equipment, not instance proximity.")
    w("struct HollowProfile { uint32_t entity, npc; float hp, eye_distance, fov; };")
    w("constexpr HollowProfile kFirstVisitHollows[] = {")
    for c in sorted(data["enemies"]["characters"], key=lambda c: c["entity"]):
        if c["model"] == "c2500" and c["phase"] == "first_visit":
            w(f"    {{{c['entity']}, {c['npc_param']}, {_f(c['npc']['hp'])}, "
              f"{_f(c['think']['eye_dist'])}, {_f(c['think']['eye_angY'])}}},")
    w("};")
    w("constexpr const HollowProfile* firstVisitHollow(uint32_t entity) {")
    w("    for (const auto& p : kFirstVisitHollows) if (p.entity == entity) return &p;")
    w("    return nullptr;")
    w("}")
    w("")
    # NPC drops are weighted alternatives, unlike the fixed/event reward lots below.
    w("enum class LootCategory : uint8_t { Weapon, Protector, Accessory, Goods };")
    w("struct EnemyLootSlot { LootCategory category; uint32_t item, count, weight, flag; };")
    w("struct EnemyLootRow { uint32_t entity, lot, flag; uint16_t first; uint8_t count; };")
    bindings, slots = [], []
    for c in sorted(data["enemies"]["characters"], key=lambda c: c["entity"]):
        if c["role"] != "enemy" or c["entity"] <= 0:
            continue
        for lot_id in c["npc"]["item_lots"]:
            lot = data["enemies"]["lots"].get(str(lot_id))
            if not lot or not lot.get("exists"):
                raise TableError(f"enemy {c['entity']}: missing lot {lot_id}")
            first = len(slots)
            for s in lot["slots"]:
                cat = s["category"]
                if cat != "none" and cat not in CATEGORY:
                    raise TableError(f"enemy lot {lot_id}: unsupported category {cat}")
                item, count, weight = s["item"] or 0, s["count"], s["base_point"]
                if weight < 0 or weight > 65535 or (item and not 0 < count <= 65535):
                    raise TableError(f"enemy lot {lot_id}: invalid slot {s}")
                slots.append((CATEGORY.get(cat, "Goods"), item, count if item else 0,
                              weight, _flag(s.get("slot_flag"))))
            n = len(slots) - first
            if not 0 < n <= 8 or sum(s[3] for s in slots[first:]) <= 0 or len(slots) > 65535:
                raise TableError(f"enemy lot {lot_id}: invalid weights or bounds")
            bindings.append((c["entity"], lot_id, _flag(lot.get("get_item_flag")), first, n))
    # The runtime reserves 32 pending drops per life. Fail conversion rather than silently
    # extending the table beyond that capacity and potentially losing an earned item.
    if len(bindings) > 32:
        raise TableError("enemy loot rows exceed the runtime's 32-drop capacity")
    w("// Base ItemLotParam weights, including empty slots. Humanity lots use a separate source mechanic.")
    w("constexpr EnemyLootSlot kEnemyLootSlots[] = {")
    for cat, item, count, weight, flag in slots:
        w(f"    {{LootCategory::{cat}, {item}, {count}, {weight}, {flag}}},")
    w("};")
    w("constexpr EnemyLootRow kEnemyLootRows[] = {")
    for entity, lot, flag, first, count in bindings:
        w(f"    {{{entity}, {lot}, {flag}, {first}, {count}}},")
    w("};")
    w("")
    w("enum class RegionShape : uint8_t { Box, Sphere };")
    w("// Runtime coordinates (x, y, -z of the MSB). Box: |dx| <= half_x, |dz| <= half_z,")
    w("// y in [y, y + height] (base anchoring, DERIVED from collision). Sphere: 3D distance <= radius.")
    w("// msb_yaw_deg orients a character placed at the region (Move / SetRespawnPoint targets).")
    w("struct Region { uint32_t id; RegionShape shape; float x, y, z, half_x, half_z, height, radius, msb_yaw_deg; };")
    w("constexpr Region kRegions[] = {")
    for r in regions(data):
        w(f"    {{{r['entity']}, RegionShape::{r['shape']}, {_f(r['x'])}, {_f(r['y'])}, {_f(r['z'])}, "
          f"{_f(r['hx'])}, {_f(r['hz'])}, {_f(r['height'])}, {_f(r['radius'])}, {_f(r['yaw'])}}},")
    w("};")
    w("")
    w("// MSB objects referenced by the datasets, runtime translate.")
    w("struct Object { uint32_t id; float x, y, z; };")
    w("constexpr Object kObjects[] = {")
    for o in objects(data):
        x, y, z = o["pos"]
        w(f"    {{{o['entity']}, {_f(x)}, {_f(y)}, {_f(z)}}},")
    w("};")
    w("")
    w("enum class ItemCategory : uint8_t { Weapon, Protector, Accessory, Goods };")
    w("struct LotItem { ItemCategory category; uint32_t item; uint16_t count; };")
    w("// ItemLotParam rows. `flag` is getItemFlagId (0: none); `next` is the next row of a lot chain")
    w("// (INFERRED lot_chain rule: each row awarded once, skipped while its flag is on).")
    w("struct LotRow { uint32_t lot; uint32_t flag; uint32_t next; uint8_t first_item; uint8_t item_count; };")
    rows = lot_rows(data)
    items: list[tuple] = []
    w("constexpr LotItem kLotItems[] = {")
    for row in rows:
        for cat, item, n in row["items"]:
            w(f"    {{ItemCategory::{CATEGORY[cat]}, {item}, {n}}},")
            items.append((cat, item, n))
    w("};")
    w("constexpr LotRow kLotRows[] = {")
    first = 0
    for row in rows:
        n = len(row["items"])
        w(f"    {{{row['lot']}, {row['flag']}, {row['next']}, {first}, {n}}},")
        first += n
    if first > 255:
        raise TableError("too many lot items for uint8_t indices")
    w("};")
    w("")
    w("enum class DoorRequirement : uint8_t { None, Goods, SpEffect };")
    w("// ObjAct doors. `obj_act` is also the event flag set on activation; `obj_act_flag` is the MSB ObjAct")
    w("// flag (0: none); `dialog` is the Event_text id shown after opening (0: none).")
    w("struct Door { uint32_t object; uint32_t obj_act; uint32_t obj_act_flag; DoorRequirement requirement;")
    w("              uint32_t requirement_id; bool constructor_disables_activation; uint16_t player_animation;")
    w("              uint32_t dialog; };")
    w("constexpr Door kDoors[] = {")
    for d in doors(data):
        w(f"    {{{d['object']}, {d['obj_act']}, {d['obj_act_flag']}, DoorRequirement::{d['kind']}, {d['id']}, "
          f"{'true' if d['constructor_disables'] else 'false'}, {d['anim']}, {d['dialog']}}},")
    w("};")
    w("")
    w("// Bonfire object, its lit flag, the paired spawn point (INFERRED suffix pairing) and position.")
    w("struct Bonfire { uint32_t object; uint32_t flag; uint32_t spawn_point; float x, y, z; };")
    w("constexpr Bonfire kBonfires[] = {")
    for b in bonfires(data):
        w(f"    {{{b['object']}, {b['flag']}, {b['spawn']}, {_f(b['x'])}, {_f(b['y'])}, {_f(b['z'])}}},")
    w("};")
    w("")
    first_visit, return_visit = visit_lists(data)
    w("// Event 11810350: characters enabled before / after the completion flag 11810000.")
    w("constexpr uint32_t kFirstVisitCharacters[] = {" + ", ".join(map(str, first_visit)) + "};")
    w("constexpr uint32_t kReturnVisitCharacters[] = {" + ", ".join(map(str, return_visit)) + "};")
    w("")
    w("// Event 11810400: class starting equipment treasures (object -> lot), enabled for PlayerClass.")
    w("struct ClassTreasure { uint8_t class_type; uint32_t object; uint32_t lot; };")
    w("constexpr ClassTreasure kClassTreasures[] = {")
    for c in class_treasures(data):
        w(f"    {{{c['class_type']}, {c['object']}, {c['lot']}}},")
    w("};")
    w("")
    w("}  // namespace ds::gameplay::asylum_source")
    return "\n".join(L) + "\n"


def load(data_dir: Path) -> tuple[dict[str, dict], dict[str, str]]:
    data, digests = {}, {}
    for name in INPUTS:
        raw = (data_dir / f"{name}.json").read_bytes()
        data[name] = json.loads(raw)
        digests[name] = hashlib.sha256(raw).hexdigest()[:16]
    return data, digests


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--data", type=Path, default=DATA)
    ap.add_argument("--out", type=Path, default=OUT)
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args(argv)
    text = render(*load(args.data))
    if args.check:
        current = args.out.read_text(encoding="utf-8") if args.out.exists() else ""
        if current != text:
            print(f"{args.out} is out of date; regenerate with python -m dsconv.gameplay.runtime_tables",
                  file=sys.stderr)
            return 1
        print(f"{args.out} is up to date")
        return 0
    args.out.write_text(text, encoding="utf-8")
    print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
