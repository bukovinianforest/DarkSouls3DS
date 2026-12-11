"""Undead Asylum c2500/c2550 kick-receiving clips, appended as production's RC phase 2.2 did.

The runtime requires the zero-poise kick reaction of these Hollows (actor_lifecycle.cpp: c2500 needs
clips 2050 and 12050, c2550 needs 2050) and logs "required source kick receiving clip=... missing"
without them. Production appended them on 2026-11-19 with an untracked script that converted each
model with only the missing clips and appended them (critical_resources.append_motions) to every map's
copy. The Burg copies get the same append in ports/burg_lineage.py; the Asylum map conversion lists
neither clip, so this port appends them to the Asylum copies of the bundle. A model that already holds
a clip is left as it is.

Writes <out>/maps/m18_01_00_00/chars/<model>/<model>.dsa for each model it changed.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
from pathlib import Path

ASYLUM = "m18_01_00_00"
CLIPS = {"c2500": (2050, 12050), "c2550": (2050,)}


def build(game: Path, bundle: Path, out: Path, cache: Path, tex3ds: Path) -> dict:
    from dsconv import character as C, formats as F, textures as T
    from dsconv.gameplay.critical_resources import append_motions
    from dsconv.profiles import PROFILES
    from dsconv.validate import validate_character_bytes

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    work = out / "work"
    report = {}
    for model, clips in CLIPS.items():
        source = bundle / "maps" / ASYLUM / "chars" / model / f"{model}.dsa"
        blob = source.read_bytes()
        have = {r[0] for r in F.read_character(blob).section("ANIM", F.CHAR_ANIM)}
        missing = tuple(c for c in clips if c not in have)
        if not missing:
            report[model] = dict(added=[], sha256=hashlib.sha256(blob).hexdigest())
            continue
        extra = work / model
        C.convert_character(game / "chr", model, [], extra, T.Tex3dsConverter(tex3ds, cache / "textures", 1),
                            PROFILES["low"], missing)
        data = append_motions(blob, (extra / f"{model}.dsa").read_bytes())
        added = [r[0] for r in F.read_character(data).section("ANIM", F.CHAR_ANIM)][-len(missing):]
        valid = validate_character_bytes(data, source.parent)
        if added != list(missing) or valid["errors"]:
            raise ValueError(f"{model}: appended {added}, wanted {list(missing)}; {valid['errors']}")
        dest = out / "maps" / ASYLUM / "chars" / model / f"{model}.dsa"
        dest.parent.mkdir(parents=True)
        dest.write_bytes(data)
        report[model] = dict(added=added, sha256=hashlib.sha256(data).hexdigest())
    if work.exists():
        shutil.rmtree(work)
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game", "bundle", "out", "cache", "tex3ds"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(build(args.game, args.bundle, args.out, args.cache, args.tex3ds), sort_keys=True))


if __name__ == "__main__":
    main()
