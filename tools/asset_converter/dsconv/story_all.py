#!/usr/bin/env python3
"""Every scene the engine tells itself (story_scene.SCENES), for all converted maps of a bundle: cutscene_<id>.dst/.dcc/.dcs and the
models only the scenes show (cinematics/<model>/).

It runs once for the whole bundle, after its maps are converted: a scene looks for the skeletons of its people and objects in the
folders of its own map and then of the others. Order: the creatures no map has (story_props.PEOPLE), the scenes, the objects these
name and the maps lack, and the scenes again, now with the skeletons of those objects.
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


def commands(stage: str, map_id: str, a, out: Path) -> list[str]:
    game, maps = str(a.game_dir), a.maps_dir
    work = Path(a.cache) / map_id                      # a folder of its own: maps are converted at the same time
    if stage == "scenes":
        return ["dsconv.story_scene", "--game-dir", game, "--map", map_id, "--map-dir", str(maps / map_id), "--siblings", str(maps),
                "--player", str(a.player), "--out-dir", str(out / map_id), "--report", str(out / map_id / "story_report.json")]
    return ["dsconv.story_props", "--game-dir", game, "--map", map_id, "--map-dir", str(out / map_id), "--cache", str(work),
            "--tex3ds", str(a.tex3ds), "--objs-from", str(maps / map_id), *(["--people"] if stage == "people" else ["--scenes", str(out / map_id)])]


def run(a) -> dict:
    from .story_props import PEOPLE
    from .story_scene import SCENES
    out = a.out or a.maps_dir
    ids = [m for m in SCENES if (a.maps_dir / m / "scene.dsm").is_file() and (not a.map or m in a.map)]
    for m in ids:
        (out / m).mkdir(parents=True, exist_ok=True)
        (Path(a.cache) / m).mkdir(parents=True, exist_ok=True)

    def one(stage: str, m: str) -> None:
        r = subprocess.run([sys.executable, "-m", *commands(stage, m, a, out)], capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(f"{stage} of {m}: {r.stderr[-1500:]}")

    with ThreadPoolExecutor(a.jobs) as pool:
        for stage, names in (("people", [m for m in ids if m in PEOPLE]), ("scenes", ids), ("props", ids), ("scenes", ids)):
            list(pool.map(lambda m: one(stage, m), names))
    result = {}
    for m in ids:
        report = out / m / "story_report.json"
        rows = json.loads(report.read_text())
        report.unlink()
        for r in rows:
            result[str(r["scene"]) if r["scene"] in SCENES[m] else f'{r["scene"]} landing in {m}'] = dict(map=m, bytes=r.get("bytes"), **{k: r[k] for k in ("error", "dcc_error") if r.get(k)},
                                      **({"missing": [x["model"] for x in r["missing_models"]]} if r.get("missing_models") else {}))
    return result


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--maps-dir", type=Path, required=True, help="the converted maps of the bundle")
    ap.add_argument("--player", type=Path, required=True, help="folder with the player's c0000.dsa")
    ap.add_argument("--tex3ds", type=Path, required=True)
    ap.add_argument("--cache", type=Path, required=True)
    ap.add_argument("--out", type=Path, help="write <map>/... here instead of into --maps-dir")
    ap.add_argument("--map", action="append", help="only this map (more than once for more)")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--report", type=Path)
    a = ap.parse_args(argv)
    result = run(a)
    if a.report:
        a.report.write_text(json.dumps(result, indent=1) + "\n")
    broken = {k: v for k, v in result.items() if "error" in v or "dcc_error" in v}
    print(f"story: {len(result)} scenes, {len(broken)} broken")
    for k, v in broken.items():
        print(k, v)
    return 1 if broken else 0


if __name__ == "__main__":
    raise SystemExit(main())
