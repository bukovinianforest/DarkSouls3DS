"""Every item and item lot of the game for the runtime: `items/catalog.dsi` and `items/details.dsi`.

The catalogue is resident: item keys, names, categories and all ItemLotParam rows. The details are read one at a time by
the menus: the one-line caption and the picture. Both hold game text or pictures and stay local.

    python -m dsconv.gameplay.item_catalog --game-dir <DSR> --out <data>/items [--no-details]

Only unimproved equipment has a row: the runtime builds the name of an improved item from it (weapon id + 100 * path +
level, armour id + level). Item lots keep the original's shape: a row's slots with their weights, the slot flag that
stands in for the row's flag (native 0x3F5D40), and whether item discovery adds to the weight. An award goes on through
consecutive row ids (native 0x3F5910). The cumulative weights (lotItemCumulate*, 32 rows) are left out.
"""
from __future__ import annotations

import argparse
import json
import struct
from pathlib import Path

from .. import formats as F
from . import item_data as I
from .sources import Sources, fmg_tables

CONSUMABLE, KEY, MATERIAL, WEAPON, SHIELD, ARMOR, RING, SPELL, AMMO = range(9)
GOODS_CATEGORY = {0: CONSUMABLE, 1: KEY, 2: MATERIAL, 4: CONSUMABLE, 5: SPELL}   # 4: nothing gives one
KIND = {"weapon": 1, "protector": 2, "accessory": 3, "goods": 0}   # gameplay::inventoryKey
ICON_FIELD = {"weapon": "iconId", "protector": "iconIdM", "accessory": "iconId", "goods": "iconId"}
ICON_SIZE = (27, 30)
WEAPON_AMMO, WEAPON_SHIELD = (13, 14), 12                            # EquipParamWeapon.weaponCategory
PYROMANCY = range(1330000, 1340000)                                  # each flame level is a row of its own


def key(category: str, item: int) -> int:
    return KIND[category] << 28 | item


def ascii_text(text: str) -> str:
    text = " ".join(text.split())
    return text.encode("ascii", "replace").decode()


def items(tables: dict, text: dict) -> list[dict]:
    out = []
    for category in ("goods", "weapon", "protector", "accessory"):
        names, captions = text[I.NAME_FMG[category]], text[I.DESCRIPTION_FMG[category]]
        for ident, r in sorted(tables[I.PARAM_OF[category]].rows.items()):
            name = ascii_text(names.get(ident) or "")
            improved = category in ("weapon", "protector") and ident % 1000 and ident not in PYROMANCY
            if not name or ident <= 0 or improved or (category == "protector" and ident < 10000):
                continue
            row = dict(key=key(category, ident), name=name, icon=int(r[ICON_FIELD[category]]), stack=1, kind=0,
                       sort=max(0, min(int(r["sortId"]), 0xFFFF)), caption=ascii_text(captions.get(ident) or ""))
            if category == "goods":
                kind = int(r["goodsType"])
                if kind not in GOODS_CATEGORY:
                    raise ValueError(f"goods {ident}: goodsType {kind}")
                row.update(category=GOODS_CATEGORY[kind], stack=max(1, int(r["maxNum"])), kind=int(r["goodsUseAnim"]))
            elif category == "weapon":
                kind = int(r["weaponCategory"])
                row.update(category=AMMO if kind in WEAPON_AMMO else SHIELD if kind == WEAPON_SHIELD else WEAPON, kind=kind)
                if kind in WEAPON_AMMO:
                    row["stack"] = 999
            elif category == "protector":
                slots = [k for k, f in enumerate(("headEquip", "bodyEquip", "armEquip", "legEquip")) if int(r[f])]
                if len(slots) != 1:
                    raise ValueError(f"protector {ident}: slots {slots}")
                row.update(category=ARMOR, kind=slots[0])
            else:
                row["category"] = RING
            out.append(row)
    return sorted(out, key=lambda r: r["key"])


def prices(tables: dict, rows: list[dict]) -> list[tuple[int, int]]:
    """What Frampt and Kaathe give for an item: every row above that has a price, and the improved equipment (weapon id +
    100 * path) whose price is not its base's."""
    out = {}
    for category in ("goods", "weapon", "protector", "accessory"):
        table = tables[I.PARAM_OF[category]].rows
        for r in rows:
            if r["key"] >> 28 == KIND[category]:
                out[r["key"]] = int(table[r["key"] & 0x0FFFFFFF]["sellValue"])
        for ident, r in table.items():
            base = out.get(key(category, ident - ident % 1000))
            if category == "weapon" and ident % 1000 and base is not None and key(category, ident) not in out and \
                    int(r["sellValue"]) != base:
                out[key(category, ident)] = int(r["sellValue"])
    bases = {r["key"] for r in rows}
    return sorted((k, max(0, v)) for k, v in out.items() if v > 0 or k not in bases)


def lots(tables: dict) -> list[dict]:
    category = {v: KIND[k] for v, k in I.LOT_CATEGORY.items()}
    out = []
    for ident, r in sorted(tables["ItemLotParam"].rows.items()):
        slots = []
        for i in range(1, 9):
            item, weight = int(r[f"lotItemId0{i}"]), int(r[f"lotItemBasePoint0{i}"])
            if weight <= 0:
                continue
            if item > 0 and int(r[f"lotItemCategory0{i}"]) not in category:
                raise ValueError(f"lot {ident} slot {i}: category {r[f'lotItemCategory0{i}']}")
            slots.append(dict(key=category[int(r[f"lotItemCategory0{i}"])] << 28 | item if item > 0 else 0, weight=weight,
                              count=int(r[f"lotItemNum0{i}"]) if item > 0 else 0,
                              flag=max(0, int(r[f"getItemFlagId0{i}"])),
                              luck=1 - int(r[f"enableLuck0{i}"])))  # the game reads the bit inverted (native 0x52A910)
        out.append(dict(id=ident, flag=max(0, int(r["getItemFlagId"])), rarity=max(0, int(r["lotItem_Rarity"])),
                        slots=slots))
    return out


def lot_flags(tables: dict) -> set[int]:
    """Every flag an award sets."""
    return {f for lot in lots(tables) for f in (lot["flag"], *(s["flag"] for s in lot["slots"])) if f > 0}


def pack(rows: list[dict], lot_rows: list[dict], price_rows: list[tuple[int, int]] = ()) -> bytes:
    icons = {n: k for k, n in enumerate(sorted({r["icon"] for r in rows}))}
    names, item_rows, lot_out, slot_out = bytearray(), [], [], []
    for r in rows:
        item_rows.append(F.ITEM_ROW.pack(r["key"], len(names), icons[r["icon"]], r["stack"], r["category"], r["kind"], r["sort"]))
        names += r["name"].encode("ascii") + b"\0"
    for lot in lot_rows:
        lot_out.append(F.ITEM_LOT.pack(lot["id"], lot["flag"], len(slot_out), len(lot["slots"]), lot["rarity"]))
        slot_out += [F.ITEM_LOT_SLOT.pack(s["key"], s["flag"], s["weight"], s["count"], s["luck"]) for s in lot["slots"]]
    w = F.ContainerWriter(F.ITEM_MAGIC, F.ITEM_VERSION)
    w.add_section("ITEM", b"".join(item_rows), len(item_rows))
    w.add_section("NAME", bytes(names), len(names))
    w.add_section("LOTR", b"".join(lot_out), len(lot_out))
    w.add_section("LOTS", b"".join(slot_out), len(slot_out))
    w.add_section("SELL", b"".join(struct.pack("<II", *p) for p in price_rows), len(price_rows))
    return w.build()


def pack_details(game: Path, rows: list[dict]) -> tuple[bytes, list[int]]:
    import numpy as np
    from ..ui import ui_atlas, ui_extract as X
    ex = X.Extractor(game)
    dialog = ex.d.dialog(X.ICON_DIALOG)
    icons, missing = [], []
    for ident in sorted({r["icon"] for r in rows}):
        cell = np.zeros((F.ITEM_ICON, F.ITEM_ICON, 4), np.uint8)
        try:
            obj = dialog.object(f"EquIcon_{ident:04d}")
            texels = ex._sprite_texels(obj.shape, f"{X.ICON_DIALOG}/{obj.name}")
            cell[:ICON_SIZE[1], :ICON_SIZE[0]] = X.resample(np.asarray(texels.convert("RGBA")), ICON_SIZE)
        except (X.ExtractError, KeyError):
            missing.append(ident)
        icons.append(ui_atlas.texture_bytes(cell, "RGBA4"))
    captions = [r["caption"].encode("ascii")[:F.ITEM_CAPTION - 1].ljust(F.ITEM_CAPTION, b"\0") for r in rows]
    w = F.ContainerWriter(F.ITEM_DETAIL_MAGIC, F.ITEM_VERSION)
    w.add_section("CAPT", b"".join(captions), len(captions))
    w.add_section("ICON", b"".join(icons), len(icons))
    return w.build(), missing


def main(argv=None) -> int:
    from ..gameparam import scan_gameparam
    ap = argparse.ArgumentParser(description="item catalogue of the whole game")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True, help="<data>/items")
    ap.add_argument("--no-details", action="store_true", help="catalog.dsi only")
    args = ap.parse_args(argv)
    tables, _ = scan_gameparam(args.game_dir)
    text, _ = fmg_tables(Sources(args.game_dir))
    rows, lot_rows = items(tables, text), lots(tables)
    args.out.mkdir(parents=True, exist_ok=True)
    catalog = pack(rows, lot_rows, prices(tables, rows))
    (args.out / "catalog.dsi").write_bytes(catalog)
    known = {r["key"] for r in rows}
    report = dict(items=len(rows), lots=len(lot_rows), slots=sum(len(x["slots"]) for x in lot_rows), bytes=len(catalog),
                  nameless=sorted({s["key"] for x in lot_rows for s in x["slots"] if s["key"] and s["key"] not in known}))
    if not args.no_details:
        details, missing = pack_details(args.game_dir, rows)
        (args.out / "details.dsi").write_bytes(details)
        report.update(detail_bytes=len(details), icons_missing=missing)
    print(json.dumps(report))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
