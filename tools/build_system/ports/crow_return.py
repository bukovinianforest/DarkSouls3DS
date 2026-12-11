"""The return crow (Firelink back to the Asylum), as production's milestone 74 step made it.

Writes in bundle layout under --out: the four return cutscenes (cutscene_<scene>*.dcc/.dcs/.dca) in
Firelink and the Asylum, the nest cinematic object cinematics/o8550 in the Asylum, and both maps'
sounds.dsb with the return cues added (the bank from --bundle is the base). Headers: writes
crow_return_source.h and adds the return cutscenes' visibility rows to the crow_transfer_source.h
that the crow-transfer step wrote (idempotent: existing return rows are replaced).

The player clips that production's script also appended are already in the player-base port.
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
from pathlib import Path

ASYLUM, FIRELINK = "m18_01_00_00", "m10_02_00_00"
ROW = re.compile(r"^    \{(\d+), \d+, \{.*\}\},$")


def splice_visibility(forward_header: str, return_header: str, forward_scenes: set[int]) -> str:
    """crow_transfer_source.h with the first-journey rows of forward_header and every row of return_header."""
    lines = forward_header.splitlines()
    rows = [line for line in lines if ROW.match(line)]
    if not rows:
        raise ValueError("the crow-transfer header has no visibility rows")
    first, last = lines.index(rows[0]), lines.index(rows[-1])
    if any(not ROW.match(line) for line in lines[first:last + 1]):
        raise ValueError("unexpected crow-transfer header layout")
    kept = [line for line in rows if int(ROW.match(line).group(1)) in forward_scenes]
    added = [line for line in return_header.splitlines() if ROW.match(line)]
    return "\n".join(lines[:first] + kept + added + lines[last + 1:]) + "\n"


def build(game: Path, bundle: Path, out: Path, cache: Path, tex3ds: Path, headers: Path) -> dict:
    from dsconv import character as C, crow_transfer as CT, textures as T
    from dsconv.animated_objects import load_remo_only_binders
    from dsconv.gamedir import detect_game, find_map_sources
    from dsconv.gameplay.crow_return import audit_source, source_header
    from dsconv.profiles import get_profile

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    (headers / "crow_return_source.h").write_text(source_header(audit_source(game)), encoding="utf-8")
    for map_id in (ASYLUM, FIRELINK):
        (out / "maps" / map_id).mkdir(parents=True)
        shutil.copyfile(bundle / "maps" / map_id / "sounds.dsb", out / "maps" / map_id / "sounds.dsb")
    # The nest object of the Asylum return cutscene, with the Asylum's textures.
    library = T.TextureLibrary()
    sources = find_map_sources(detect_game(game), ASYLUM)
    for binder in sources.tpf_binders:
        library.add_binder(binder)
    for tpf in sources.loose_tpfs:
        library.add_loose_tpf(tpf)
    binders = load_remo_only_binders(game / "obj", "o8550")
    binders.game_root = game
    nest = out / "maps" / ASYLUM / "cinematics" / "o8550"
    nest.mkdir(parents=True)
    C.convert_character(None, "o8550", [], nest, T.Tex3dsConverter(tex3ds, cache / "textures", jobs=2),
                        get_profile("low"), anim_ids=(), binders=binders,
                        texture_source=lambda n: library.get(n).loader() if library.get(n) else None)
    report = CT.export(game, out, cache / "cinematic-sounds", scenes=CT.RETURN_SCENES)
    forward = headers / "crow_transfer_source.h"
    forward.write_text(splice_visibility(forward.read_text(encoding="utf-8"), CT.visibility_header(report),
                                         {scene for scene, *_ in CT.SCENES}), encoding="utf-8")
    return {scene: sorted(entry["files"]) for scene, entry in report.items()}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game", "bundle", "out", "cache", "tex3ds", "headers"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(build(args.game, args.bundle, args.out, args.cache, args.tex3ds, args.headers), sort_keys=True))


if __name__ == "__main__":
    main()
