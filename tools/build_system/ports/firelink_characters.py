"""Firelink Shrine characters as production made them, on the tracked converter.

- c1201, c2540, c2550 (enemies) and c2510 (merchant): gameplay.firelink_encounters data and
  gameplay.burg_encounters.convert_assets (firelink-encounters, 2026-11-15), then the critical,
  phase-2 and kick clips appended in order (critical_resources.append_motions).
- n6070 and n6270 (Firelink humans): equipment and hair from PARAM (milestone 6 convert_npcs and
  convert_crestfallen), then gameplay.neutral_npc adds the Crestfallen Warrior's combat data.

character_chains.json "firelink" holds the clip ids and two pins that keep production's result:
production had no chase clip 500 for the enemies, and converted the humans before the BC1
punch-through alpha change (commit 43c3970), so their BC1 alpha stays opaque. Writes
<out>/maps/m10_02_00_00/chars/<model>/ and firelink_encounter_tables.h,
crestfallen_source_tables.h and neutral_npc_source_tables.h into --headers.
"""
from __future__ import annotations

import argparse
import json
import shutil
from pathlib import Path

FIRELINK = "m10_02_00_00"


def _bc1_alpha_opaque(decode):
    def decode_dds(dds: bytes):
        image, fmt = decode(dds)
        if fmt == "BC1":
            image = image.copy()
            image[..., 3] = 255
        return image, fmt
    return decode_dds


def _human(game: Path, tables: dict, placement: dict, entity: int, out: Path, conv, hair: bool) -> None:
    from dsconv import character as C, npc_appearance as NA, player as P
    from dsconv.profiles import PROFILES
    from dsconv.validate import validate_character_bytes

    armor, weapons = P.resolve_equipment(tables, ("class", entity))
    armor = tuple(a if a in tables["EquipParamProtector"].rows else a - a % 100 for a in armor)
    names, hidden, _ = P.armor_parts(tables["EquipParamProtector"].rows, armor, game / "parts")
    held, weapon_report = P.weapon_parts(tables["EquipParamWeapon"].rows, weapons, game / "parts")
    hair_part = NA.hair_part(tables, entity, game / "parts") if hair else None
    if hair_part:
        names.append(hair_part["part"])
    binders = P.load_player_binders(game / "chr", game / "parts", names, held)
    binders.game_root = game
    if hair_part:
        hair_part["textures"] = NA.bind_hair_colour(binders, hair_part)
    # Shields (weapon category 12) on the left hand face the other way.
    binders.part_local_rotations = {
        q["part"]: ((1, 0, 0), (0, -1, 0), (0, 0, -1)) for q in weapon_report
        if q["bone"] == "L_Weapon"
        and tables["EquipParamWeapon"].rows[q["weapon"] - q["weapon"] % 100]["weaponCategory"] == 12}
    p = placement
    inst = (p["msb_part"], p["position_runtime"], p["yaw_runtime_rad"], (0xffffffff,) * 4, entity, 0xffffffff)
    target = out / "maps" / FIRELINK / "chars" / f"n{entity}"
    C.convert_character(game / "chr", f"n{entity}", [inst], target, conv, PROFILES["low"],
                        (p["default_animation"] or 0,), binders=binders, hidden_parts=hidden, min_texture_px=64)
    validation = validate_character_bytes((target / f"n{entity}.dsa").read_bytes(), target)
    if validation["errors"]:
        raise ValueError(validation)


def build(game: Path, record: dict, out: Path, cache: Path, tex3ds: Path, headers: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB

    from dsconv import character as C, textures as T
    from dsconv.gameparam import scan_gameparam
    from dsconv.gameplay import burg_encounters as B, firelink_encounters as FE
    from dsconv.gameplay import npc_animation_dependencies as NAD
    from dsconv.gameplay.critical_resources import append_motions
    from dsconv.gameplay.neutral_npc import convert as crestfallen_combat
    from dsconv.gameplay.npc_data import character_placements
    from dsconv.profiles import PROFILES

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    pins = record["firelink"]
    work = out / "work"
    for folder in ("source", "map"):
        (work / folder).mkdir(parents=True)
    chars = out / "maps" / FIRELINK / "chars"

    # Enemies and merchant
    data = FE.extract(game, work / "source")
    (headers / "firelink_encounter_tables.h").write_text(FE.header(data), encoding="utf-8")
    required = NAD.required_clips
    left_out = set(pins["without_clips"])
    NAD.required_clips = lambda d, model: {c for c in required(d, model) if c not in left_out}
    try:
        B.convert_assets(game, work / "map", cache, tex3ds, data, models=("c2540", "c2550", "c1201"))
    finally:
        NAD.required_clips = required
    m = data["merchant"]
    C.convert_character(game / "chr", "c2510",
                        [(m["msb_part"], m["position_runtime"], m["yaw_runtime_rad"], (0xffffffff,) * 4, 6240, 0)],
                        work / "map" / "chars" / "c2510", T.Tex3dsConverter(tex3ds, cache / "textures", 1),
                        PROFILES["low"], tuple(pins["merchant_clips"]))
    shutil.copytree(work / "map" / "chars", chars)
    for model, chain in pins["appends"].items():
        model_bytes = (chars / model / f"{model}.dsa").read_bytes()
        for index, clips in enumerate(chain):
            dest = work / "appends" / f"{model}-{index}"
            C.convert_character(game / "chr", model, [], dest, T.Tex3dsConverter(tex3ds, cache / "textures", 1),
                                PROFILES["low"], tuple(clips))
            model_bytes = append_motions(model_bytes, (dest / f"{model}.dsa").read_bytes())
        (chars / model / f"{model}.dsa").write_bytes(model_bytes)

    # Humans, converted before the BC1 alpha change
    tables, _ = scan_gameparam(game)
    placements = {p["entity"]: p for p in character_placements(MSB.from_path(game / "map" / "MapStudio" / f"{FIRELINK}.msb"))}
    conv = T.Tex3dsConverter(tex3ds, cache / "textures", 1)
    legacy = set(pins["legacy_bc1_alpha_models"])
    decode = T.decode_dds
    try:
        for entity, hair in ((6070, False), (6270, True)):
            T.decode_dds = _bc1_alpha_opaque(decode) if f"n{entity}" in legacy else decode
            _human(game, tables, placements[entity], entity, out, conv, hair)
    finally:
        T.decode_dds = decode
    crestfallen = work / "crestfallen"
    crestfallen_combat(game, out, crestfallen, cache, tex3ds)
    shutil.copyfile(crestfallen / "replacement" / "maps" / FIRELINK / "chars" / "n6270" / "n6270.dsa",
                    chars / "n6270" / "n6270.dsa")
    for name in ("crestfallen_source_tables.h", "neutral_npc_source_tables.h"):
        shutil.copyfile(crestfallen / name, headers / name)
    shutil.rmtree(work)
    return {model.name: sorted(p.name for p in model.iterdir()) for model in sorted(chars.iterdir())}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game", "record", "out", "cache", "tex3ds", "headers"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    record = json.loads(args.record.read_text(encoding="utf-8"))
    print(json.dumps(build(args.game, record, args.out, args.cache, args.tex3ds, args.headers), sort_keys=True))


if __name__ == "__main__":
    main()
