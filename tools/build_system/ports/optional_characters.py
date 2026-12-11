"""Optional-encounter characters as production's append chains made them, on the tracked converter.

- c2792 (Undead Burg): gameplay.optional_encounters data, gameplay.burg_encounters.convert_assets,
  then the clips of character_chains.json appended in order (critical_resources.append_motions).
- c2792 (Asylum): gameplay.asylum_return reuses the final Burg model with the Asylum instances.
- n6024 (Hollow Oscar, Asylum): gameplay.optional_humanoid.convert_oscar with the recorded clip
  list, then the recorded appends.

Writes <out>/maps/<map>/chars/<model>/ in bundle layout, and optional_encounter_tables.h,
asylum_return_source_tables.h and humanoid_source_tables.h into --headers.
"""
from __future__ import annotations

import argparse
import json
import shutil
from pathlib import Path

ASYLUM, BURG = "m18_01_00_00", "m10_01_00_00"


def _append(data: bytes, convert, chain: list[list[int]], work: Path) -> bytes:
    from dsconv.gameplay.critical_resources import append_motions

    for index, clips in enumerate(chain):
        extra = convert(work / f"append-{index}", tuple(clips))
        data = append_motions(data, extra)
    return data


def build(game: Path, record: dict, out: Path, cache: Path, tex3ds: Path, headers: Path) -> dict:
    from dsconv import character as C, textures as T
    from dsconv.gameplay import asylum_return as AR, burg_encounters as B, optional_encounters as OE
    from dsconv.gameplay.optional_humanoid import convert_oscar
    from dsconv.profiles import PROFILES

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    work = out / "work"
    for folder in ("optional-source", "burg", "asylum-return"):
        (work / folder).mkdir(parents=True)
    report = {}

    # c2792 in the Undead Burg
    data = OE.extract(game, work / "optional-source")
    (headers / "optional_encounter_tables.h").write_text(OE.header(data), encoding="utf-8")
    B.convert_assets(game, work / "burg", cache, tex3ds, data, models=("c2792",))
    burg = work / "burg" / "chars" / "c2792"

    def convert_c2792(dest: Path, clips: tuple[int, ...]) -> bytes:
        C.convert_character(game / "chr", "c2792", [], dest, T.Tex3dsConverter(tex3ds, cache / "textures", 1),
                            PROFILES["low"], clips)
        return (dest / "c2792.dsa").read_bytes()

    final = _append((burg / "c2792.dsa").read_bytes(), convert_c2792, record["c2792"]["appends"], work / "c2792")
    target = out / "maps" / BURG / "chars" / "c2792"
    shutil.copytree(burg, target)
    (target / "c2792.dsa").write_bytes(final)
    report["c2792"] = sorted(p.name for p in target.iterdir())

    # c2792 in the Asylum: the Burg model with the Asylum instances
    returning = AR.extract(game, work / "asylum-return")
    (headers / "asylum_return_source_tables.h").write_text(AR.header(returning), encoding="utf-8")
    AR.reuse_character(returning, target / "c2792.dsa", out / "maps" / ASYLUM / "chars" / "c2792" / "c2792.dsa")

    # n6024, Hollow Oscar
    oscar = record["n6024"]
    convert_oscar(game, work / "n6024", cache, tex3ds, anim_ids=tuple(oscar["clips"]))
    shutil.copyfile(work / "n6024" / "humanoid_source_tables.h", headers / "humanoid_source_tables.h")

    def convert_n6024(dest: Path, clips: tuple[int, ...]) -> bytes:
        convert_oscar(game, dest, cache, tex3ds, anim_ids=clips)
        return (dest / "n6024" / "n6024.dsa").read_bytes()

    base = work / "n6024" / "n6024"
    final = _append((base / "n6024.dsa").read_bytes(), convert_n6024, oscar["appends"], work / "n6024-appends")
    target = out / "maps" / ASYLUM / "chars" / "n6024"
    shutil.copytree(base, target)
    (target / "n6024.dsa").write_bytes(final)
    report["n6024"] = sorted(p.name for p in target.iterdir())
    shutil.rmtree(work)
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game", "record", "out", "cache", "tex3ds", "headers"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    record = json.loads(args.record.read_text(encoding="utf-8"))
    print(json.dumps(build(args.game, record, args.out, args.cache, args.tex3ds, args.headers), sort_keys=True))


if __name__ == "__main__":
    main()
