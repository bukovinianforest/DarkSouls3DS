"""Undead Burg c2500/c2540/c2550 as production grew them before the Parish steps, on the tracked converter.

Production did not convert these models once: each went through a chain of steps between
2026-11-14 and 2026-12-04, and the recipe's burg-encounters step gives a different model. This port
replays that chain from burg_lineage.json (numbers and part names only):

1. legacy base: character.convert_character with the recorded INST rows, clips and behaviour
   variation (the rows are the rounded ones of that time, which cannot be recomputed from the MSB);
2. the critical, phase 2 and kick clips, each converted alone and appended in order
   (critical_resources.append_motions);
3. burg_restoration.extend_model once per recorded part list, with the gameplay.burg_encounters
   actors of this model limited to that list (production's lists of that time);
4. for c2550, gameplay.crossbow_variant.

Writes <out>/maps/m10_01_00_00/chars/<model>/<model>.dsa; the textures stay those of burg-encounters.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
from pathlib import Path

BURG = "m10_01_00_00"


def _sha(blob: bytes) -> str:
    return hashlib.sha256(blob).hexdigest()


def build(game: Path, record: dict, out: Path, cache: Path, tex3ds: Path) -> dict:
    from dsconv import character as C, textures as T
    from dsconv.gameparam import scan_gameparam
    from dsconv.gameplay import burg_encounters as B, burg_restoration as R, crossbow_variant as X
    from dsconv.gameplay.critical_resources import append_motions
    from dsconv.profiles import PROFILES
    from dsconv.validate import validate_character_bytes

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    work = out / "work"
    work.mkdir(parents=True)
    tables, _ = scan_gameparam(game)
    data = B.extract(game, work / "source")
    report = {}
    for model, spec in record["models"].items():
        folder = work / model
        chain = []

        base = folder / "base"
        rows = [(r["part"], tuple(r["position"]), r["yaw"], tuple(r["draw_groups"]), r["entity"], r["display_mask"])
                for r in spec["instances"]]
        combat = {"behavior_variation": spec["variation"], "behavior_rows": tables["BehaviorParam"].rows,
                  "atk_rows": tables["AtkParam_Npc"].rows}
        C.convert_character(game / "chr", model, rows, base, T.Tex3dsConverter(tex3ds, cache / "textures", 1),
                            PROFILES["low"], tuple(spec["clips"]), combat=combat)
        blob = (base / f"{model}.dsa").read_bytes()
        chain.append(_sha(blob))

        for index, clips in enumerate(spec["appends"]):
            extra = folder / f"append-{index}"
            C.convert_character(game / "chr", model, [], extra, T.Tex3dsConverter(tex3ds, cache / "textures", 1),
                                PROFILES["low"], tuple(clips))
            blob = append_motions(blob, (extra / f"{model}.dsa").read_bytes())
            chain.append(_sha(blob))

        for index, parts in enumerate(spec["extends"]):
            keep = set(parts)
            limited = dict(data, actors=[a for a in data["actors"] if a["model"] != model or a["msb_part"] in keep])
            before, after = folder / f"extend-{index}-before.dsa", folder / f"extend-{index}.dsa"
            before.write_bytes(blob)
            shutil.copyfile(before, after)
            R.extend_model(game, before, after, folder / f"extend-{index}-donor", cache, tex3ds, limited, model)
            blob = after.read_bytes()
            chain.append(_sha(blob))

        if spec["crossbow"]:
            before = folder / "crossbow-before.dsa"
            before.write_bytes(blob)
            X.build(game, before, folder / "crossbow.dsa", folder / "crossbow-work", tex3ds)
            blob = (folder / "crossbow.dsa").read_bytes()
            chain.append(_sha(blob))

        valid = validate_character_bytes(blob, base)
        if valid["errors"]:
            raise ValueError(f"{model}: {valid['errors']}")
        dest = out / "maps" / BURG / "chars" / model / f"{model}.dsa"
        dest.parent.mkdir(parents=True)
        dest.write_bytes(blob)
        report[model] = chain
    shutil.rmtree(work)
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game", "record", "out", "cache", "tex3ds"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    record = json.loads(args.record.read_text(encoding="utf-8"))
    print(json.dumps(build(args.game, record, args.out, args.cache, args.tex3ds), sort_keys=True))


if __name__ == "__main__":
    main()
