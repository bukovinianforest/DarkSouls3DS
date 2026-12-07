"""Item lots, treasures, item rows and object-action requirements as facts.

All rows come from `gameparam.scan_gameparam` (PARAMDEF-driven decoding); treasures from the MSB.

Lot chains: several Asylum lots exist as runs of consecutive ids (1080/1081/1082, 2660/2661,
6020/6021/6022) whose item flags the event scripts set and clear as a group (EMEVD 11810300). That an
award of lot N also awards N+1, N+2, ... is not written in these files; `lot_chain` lists the run and
the datasets label the rule INFERRED.
"""
from __future__ import annotations

from dataclasses import dataclass

# ItemLotParam.lotItemCategoryNN
LOT_CATEGORY = {0: "weapon", 0x10000000: "protector", 0x20000000: "accessory", 0x40000000: "goods"}
# EMEVD ItemType (e.g. ItemDropped(item_type=3))
EVENT_ITEM_TYPE = {0: "weapon", 1: "protector", 2: "accessory", 3: "goods"}
PARAM_OF = {"weapon": "EquipParamWeapon", "protector": "EquipParamProtector",
            "accessory": "EquipParamAccessory", "goods": "EquipParamGoods"}
NAME_FMG = {"weapon": "Weapon_name", "protector": "Armor_name", "accessory": "Accessory_name", "goods": "Item_name"}
DESCRIPTION_FMG = {"weapon": "Weapon_description", "protector": "Armor_description",
                   "accessory": "Accessory_description", "goods": "Item_description"}

GOODS_FIELDS = ("goodsType", "isConsume", "maxNum", "refCategory", "refId", "replaceItemId", "sortId", "iconId",
                "goodsUseAnim", "isDeposit", "isDrop", "isDiscard", "isMultiDrop", "isAutoReplenish")
OBJ_ACT_FIELDS = ("spQualifiedType", "spQualifiedId", "spQualifiedType2", "spQualifiedId2",
                  "spQualifiedPassEventFlag", "actionEnableMsgId", "actionFailedMsgId", "validDist",
                  "validPlayerAngle", "validObjAngle", "playerAnimId", "chrAnimId", "objAnimId", "objDummyId",
                  "eventKickTiming")
# ObjActParam.spQualifiedType as used by the Asylum rows: 1 with a goods id, 2 with a SpEffect id.
QUALIFIER = {0: None, 1: "goods", 2: "speffect"}


@dataclass
class LotSlot:
    slot: int
    category: str
    item_id: int                     # 0: the "nothing" share of the lot
    count: int
    base_point: int
    flag: int                        # per-slot getItemFlagIdNN (0 / -1: none)


@dataclass
class Lot:
    lot_id: int
    flag: int                        # getItemFlagId (-1: none)
    rarity: int
    slots: list[LotSlot]

    def items(self) -> list[LotSlot]:
        return [s for s in self.slots if s.item_id > 0]

    def to_dict(self) -> dict:
        return {"lot": self.lot_id, "get_item_flag": self.flag if self.flag > 0 else None,
                "rarity": self.rarity,
                "slots": [{"slot": s.slot, "category": s.category, "item": s.item_id or None, "count": s.count,
                           "base_point": s.base_point, "slot_flag": s.flag if s.flag > 0 else None}
                          for s in self.slots if s.item_id > 0 or s.base_point > 0]}


def read_lot(tables: dict, lot_id: int) -> Lot | None:
    r = tables["ItemLotParam"].rows.get(lot_id)
    if r is None:
        return None
    slots = []
    for i in range(1, 9):
        n = f"0{i}"
        item = int(r[f"lotItemId{n}"])
        cat = "none" if item <= 0 else LOT_CATEGORY.get(int(r[f"lotItemCategory{n}"]), f"category_{r[f'lotItemCategory{n}']}")
        slots.append(LotSlot(i, cat, max(item, 0), int(r[f"lotItemNum{n}"]),
                             int(r[f"lotItemBasePoint{n}"]), int(r[f"getItemFlagId{n}"])))
    return Lot(lot_id, int(r["getItemFlagId"]), int(r["lotItem_Rarity"]), slots)


def lot_chain(tables: dict, lot_id: int) -> list[int]:
    """`lot_id` and the consecutive rows after it (see the module note: INFERRED award rule)."""
    rows, out = tables["ItemLotParam"].rows, []
    while lot_id in rows:
        out.append(lot_id)
        lot_id += 1
    return out


def item_row(tables: dict, category: str, item_id: int) -> dict | None:
    return tables[PARAM_OF[category]].rows.get(item_id)


def goods_facts(tables: dict, goods_id: int) -> dict | None:
    r = item_row(tables, "goods", goods_id)
    return None if r is None else {k: r[k] for k in GOODS_FIELDS if k in r}


def obj_act(tables: dict, param_id: int) -> dict | None:
    r = tables["ObjActParam"].rows.get(param_id)
    if r is None:
        return None
    d = {k: r[k] for k in OBJ_ACT_FIELDS if k in r}
    d["requires"] = None
    q = QUALIFIER.get(int(r["spQualifiedType"]), f"type_{r['spQualifiedType']}")
    if q:
        d["requires"] = {"kind": q, "id": int(r["spQualifiedId"])}
    return d


def treasures(msb) -> list[dict]:
    out = []
    for t in msb.treasures:
        part = t.treasure_part
        out.append({"msb_event": t.name, "part": part.name if part else None,
                    "part_entity": part.entity_id if part and part.entity_id > 0 else None,
                    "lots": [x for x in (t.item_lot_1, t.item_lot_2, t.item_lot_3, t.item_lot_4, t.item_lot_5) if x > 0],
                    "hidden": bool(t.is_hidden), "in_chest": bool(t.is_in_chest)})
    return out
