"""The player model (c0000) as production had it before the Drake Sword step.

Production grew c0000 with about ten bundle-editing scripts: the Asylum conversion and its copies into
Firelink and the Undead Burg, locomotion and firebomb clips, the Warrior geometry, three combat clips
and the character-creation hair. Most of those scripts are untracked, and the tracked ones need the
version-1 model that the converter no longer writes. Their net result (bundle 8dba5db48cc92933) is the
current converter's default player with a fixed clip order per map and production's dummy order
(player_clip_order.json, ids only), plus c0000_h1.dsa: the hair-1 geometry over the same animation
sections. The converter also writes dummy 1 (the Drake Sword bullet origin); production had it only
after the Drake Sword step, which appends it itself, so it is left out here. The spell cast points
(CAST_DUMMIES: source c0000 dummies 3, 7, 132, 8 and 120, named by the a00 cast clips' TAE event 64; see
magic_source_tables.h), the points the crossbows shoot from (dsconv.player.CROSSBOW_MUZZLES) and the points a
mimic holds the player by (THROW_DUMMIES) were never in production and follow the recorded ones.

Writes <out>/<map>/{c0000.dsa, c0000_h1.dsa, *.t3x} for every map in the order file.
"""
from __future__ import annotations

import argparse
import json
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

# c0000 FLVER dummies the spell cast clips name (magic_source::kCastClips); after the
# recorded production order so every existing binding keeps its index.
CAST_DUMMIES = (3, 7, 132, 8, 120)
# The mimic's grab and the player's critical on it (ThrowParam 22700 and 12700, critical_source_tables.h).
THROW_DUMMIES = (228, 245)


def _convert(game: Path, out: Path, tex3ds: Path, cache: Path, order: tuple[int, ...], hair: int) -> None:
    from dsconv import formats as F
    from dsconv.gameparam import scan_gameparam
    from dsconv.player import DEFAULT_PLAYER, convert_player
    from dsconv.profiles import get_profile
    from dsconv.textures import Tex3dsConverter

    tables, _ = scan_gameparam(game)
    out.mkdir(parents=True)
    result = convert_player(game, tables, DEFAULT_PLAYER, out, Tex3dsConverter(tex3ds, cache, 1),
                            get_profile("low"), anim_ids=order, hair=hair)
    if result.stats["missing_animations"]:
        raise ValueError(f"player clips missing from the game files: {result.stats['missing_animations']}")
    written = [row[0] for row in F.read_character((out / "c0000.dsa").read_bytes()).section("ANIM", F.CHAR_ANIM)]
    if written != list(order):
        raise ValueError("the converter did not keep the requested clip order")


def _with_dummies(data: bytes, ids: tuple[int, ...]) -> bytes:
    """DMY1 with production's dummy ids in production's order; each row is the converter's."""
    from dsconv import formats as F

    model = F.read_character(data)
    rows = {row[0]: row for row in model.section("DMY1", F.CHAR_DUMMY)}
    missing = [i for i in ids if i not in rows]
    if missing:
        raise ValueError(f"the converter wrote no player dummies {missing}")
    writer = F.ContainerWriter(F.CHAR_MAGIC, model.version)
    for tag in model.sections:
        if tag == "DMY1":
            writer.add_section(tag, b"".join(F.CHAR_DUMMY.pack(*rows[i]) for i in ids), len(ids))
        else:
            writer.add_section(tag, *model.section(tag))
    return writer.build()


def kept_dummies(recorded: list[int]) -> tuple[int, ...]:
    from dsconv.player import CROSSBOW_MUZZLES

    return (*recorded, *CAST_DUMMIES, *CROSSBOW_MUZZLES, *THROW_DUMMIES)


def build(game: Path, order_file: Path, out: Path, tex3ds: Path, cache: Path, jobs: int) -> dict:
    from dsconv.gameplay.player_equipment_resources import replace_geometry

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    recorded = json.loads(order_file.read_text(encoding="utf-8"))
    orders = {m: tuple(ids) for m, ids in recorded["maps"].items()}
    dummies = kept_dummies(recorded["dummies"])
    distinct = sorted(set(orders.values()))
    # Hair 1 needs only its geometry: c0000_h1.dsa keeps the hair-0 animation sections, as the
    # character-creation step made it (and as creator_resources rebuilds it later).
    jobs_list = [(f"order{i}", order, 0) for i, order in enumerate(distinct)] + [("hair1", (0,), 1)]
    work = out / "conversions"
    with ProcessPoolExecutor(max_workers=max(1, min(jobs, len(jobs_list)))) as pool:
        futures = [pool.submit(_convert, game, work / name, tex3ds, cache / name, order, hair)
                   for name, order, hair in jobs_list]
        for future in futures:
            future.result()
    hair1 = work / "hair1"
    report = {}
    for map_id, order in sorted(orders.items()):
        conversion = work / f"order{distinct.index(order)}"
        dest = out / map_id
        dest.mkdir(parents=True)
        base = _with_dummies((conversion / "c0000.dsa").read_bytes(), dummies)
        (dest / "c0000.dsa").write_bytes(base)
        (dest / "c0000_h1.dsa").write_bytes(replace_geometry(base, (hair1 / "c0000.dsa").read_bytes()))
        textures = {}
        for source in (conversion, hair1):
            for texture in sorted(source.glob("*.t3x")):
                data = texture.read_bytes()
                if textures.setdefault(texture.name, data) != data:
                    raise ValueError(f"hair 0 and hair 1 convert {texture.name} differently")
        for name, data in textures.items():
            (dest / name).write_bytes(data)
        report[map_id] = {"clips": len(order), "dummies": len(dummies), "textures": len(textures)}
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game", "order", "out", "tex3ds", "cache"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=1)
    args = parser.parse_args()
    report = build(args.game, args.order, args.out, args.tex3ds, args.cache, args.jobs)
    print(json.dumps(report, sort_keys=True))


if __name__ == "__main__":
    main()
