"""Adjacent-map visuals for the Undead Burg and Firelink: dsconv.adjacent_visuals.export on both maps.

Production ran this export twice: world-visuals (2026-11-28) and the D2 fix (2026-12-04), which
re-exposes the copied light rows. The tracked module is the fixed one, so one run gives both
results: the other map's chunks and textures copied in (`adj_*` for name clashes), and the merged
lighting.dsl. Both maps read the same pre-step bundle, because each export refuses a foreign map
that already holds adjacent copies. adjacent_visuals.json pins the production name of copies whose
name is not the hash of their current content.

Writes <out>/maps/<map>/{scene.dsm, lighting.dsl, textures/*.t3x}.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path


def build(bundle: Path, out: Path, record: dict) -> dict:
    from dsconv import adjacent_visuals as AV

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    report = {}
    for mid in AV.MAPS:
        pins = {row["sha256"]: row["name"] for row in record["names"].get(mid, [])}
        row = AV.export(bundle, out, mid, names=pins)
        written = {Path(c["file"]).stem for c in row["texture_copies"]}
        report[mid] = {"chunks": len(row["records"]), "textures": len(row["texture_copies"]),
                       "pinned": sorted(written & set(pins.values())),
                       "unused_pins": sorted(set(pins.values()) - written)}
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("bundle", "record", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    record = json.loads(args.record.read_text(encoding="utf-8"))
    print(json.dumps(build(args.bundle, args.out, record), sort_keys=True))


if __name__ == "__main__":
    main()
