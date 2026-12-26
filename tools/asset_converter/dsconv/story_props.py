"""Models of the objects that story scenes move (cutscene_<id>.dst, version 2) and that their map does not load.

A prop of kind Object is drawn by the map's own instance when the map has `objs/<name>/`; otherwise from
`cinematics/<name>/<name>.dsa` (same format, textures beside it), found by the first five characters of the part name
(o1190_0000 -> o1190). This module lists the Object props without an objs/ folder and exports each such model with the
existing exporter (character.convert_character, as bell_gargoyles does for o1303): mesh, textures and the FLVER skeleton,
no clips (the scene moves the bones). Objects of another map come from the same game obj/ folder; their textures from
the map the part lives in.

    python -m dsconv.story_props --game-dir <DSR> --map m10_01_00_00 --map-dir <out>/m10_01_00_00 \
        --scenes <dir with cutscene_*.dst> --cache <textures> --tex3ds <tex3ds> [--objs-from <converted map dir>]
"""
from __future__ import annotations

import argparse
import json
import math
import re
import struct
import zlib
from pathlib import Path

from . import formats as F

NAME = re.compile(r"o\d{4}")
PIECE = re.compile(r"m\d{4}B\d")
ROOT = struct.Struct("<3f4h")                    # a root row: place, quaternion (x, y, z, w) / 32767


def map_name(code: int) -> str:
    """1001 -> m10_01_00_00 (area * 100 + block, as in STORY_PROP.map)."""
    return f"m{code // 100:02d}_{code % 100:02d}_00_00"


def parse(data: bytes) -> dict:
    """A version-2 .dst: scene, and per cut its props with their root rows (x, y, z, qx, qy, qz, qw)."""
    magic, version, n_cuts, n_actors, n_cues, n_props, _, scene, n_data, _, crc, *_ = F.STORY_HEADER.unpack_from(data, 0)
    if magic != b"DST1" or version != F.STORY_VERSION:
        raise ValueError(f"not a version {F.STORY_VERSION} story scene")
    at = F.STORY_HEADER.size
    cuts = [F.STORY_CUT.unpack_from(data, at + i * F.STORY_CUT.size) for i in range(n_cuts)]
    at += n_cuts * F.STORY_CUT.size + n_actors * F.STORY_ACTOR.size
    props = [F.STORY_PROP.unpack_from(data, at + i * F.STORY_PROP.size) for i in range(n_props)]
    at += n_props * F.STORY_PROP.size + n_cues * F.STORY_CUE.size
    if zlib.crc32(data[F.STORY_HEADER.size:]) & 0xFFFFFFFF != crc:
        raise ValueError(f"scene {scene}: checksum")
    blob = data[at:at + n_data]
    out = []
    for cut in cuts:
        row = []
        for p in props[cut[6]:cut[6] + cut[7]]:
            part, model, entity, map_code, kind, _, bones, frames, rate, stride, offset = p
            start = offset + bones * F.STORY_BONE.size
            roots = [ROOT.unpack_from(blob, start + i * ROOT.size) for i in range(frames)]
            row.append(dict(part=part.split(b"\0")[0].decode(), model=model.split(b"\0")[0].decode(), entity=entity,
                            map=map_code, kind=kind, bones=bones, frames=frames,
                            roots=[(*r[:3], *(v / 32767 for v in r[3:])) for r in roots]))
        out.append(dict(cut=cut[0], map=cut[9], elsewhere=bool(cut[8] & F.STORY_CUT_ELSEWHERE), props=row))
    return dict(scene=scene, cuts=out)


def model_of(part: str) -> str | None:
    """The object model of a part name (its first five characters: o1190_0000 -> o1190, A10B01_o1950_0000 -> o1950)."""
    m = NAME.search(part)
    return m.group(0) if m else None


def needed(scenes: list[dict], have: set[str]) -> dict[str, dict]:
    """model -> dict(scenes, maps (where the parts live), parts) for the Object props whose model is not in `have` (the
    map's objs/ folders)."""
    out: dict[str, dict] = {}
    for s in scenes:
        for cut in s["cuts"]:
            for p in cut["props"]:
                if p["kind"] != F.STORY_PROP_OBJECT:
                    continue
                model = model_of(p["part"])
                if model is None or model in have:
                    continue
                e = out.setdefault(model, dict(scenes=set(), maps=set(), parts=set()))
                e["scenes"].add(s["scene"])
                e["maps"].add(p["map"])
                e["parts"].add(p["part"])
    return out


def load(scene) -> dict:
    return parse(scene if isinstance(scene, (bytes, bytearray)) else Path(scene).read_bytes())


def _binders(obj_dir: Path, model: str):
    """The objbnd's mesh and textures; bones are the FLVER's (reference only, no clip: the scene poses them)."""
    from types import SimpleNamespace
    from soulstruct.containers import Binder, TPF
    binder = Binder.from_path(obj_dir / f"{model}.objbnd.dcx")
    flver = next((e for e in binder.entries if e.name.lower().endswith(".flver")), None)
    if flver is None:
        raise ValueError(f"{model}: objbnd has no FLVER")
    return SimpleNamespace(model=model, flver=bytes(flver.data), anibnd=SimpleNamespace(entries=[]),
                           tpfs=[TPF.from_bytes(e.data) for e in binder.entries if e.name.lower().endswith(".tpf")],
                           remo_reference_only=True)


# Creatures a map's scenes show that the map itself has none of: their mesh alone, before the scenes are converted (story_scene
# needs the skeleton). The giant of Sen's Fortress in the Parish's scene, the hand in the Darkroot one, the bats that carry the
# player. 140015 shows the giant only in the cuts of another map, which are passed over.
PEOPLE = {"m10_01_00_00": ("c2860",), "m12_00_00_00": ("c4500",), "m15_00_00_00": ("c2260",)}


def export_person(game: Path, model: str, dest: Path, converter) -> dict:
    from types import SimpleNamespace
    from . import character as C
    from .profiles import get_profile
    _, _, flver, tpfs = C._load_binders(game / "chr", model)
    if model == "c2860":                                    # its materials name the texture binder of c2869
        tpfs = tpfs + C._load_binders_textures_only(game / "chr", "c2869")[3]
    dest.mkdir(parents=True, exist_ok=True)
    for old in dest.glob("*"):
        old.unlink()
    C.convert_character(None, model, [], dest, converter, get_profile("low"), anim_ids=(),
                        binders=SimpleNamespace(model=model, flver=bytes(flver.data), anibnd=SimpleNamespace(entries=[]), tpfs=tpfs,
                                                remo_reference_only=True, game_root=game))
    files = sorted(dest.iterdir())
    return dict(model=model, dsa=(dest / f"{model}.dsa").stat().st_size, textures=sum(p.stat().st_size for p in files if p.suffix == ".t3x"))


def convert_people(game, map_id: str, map_dir, cache, tex3ds) -> dict:
    """PEOPLE of the map -> map_dir/cinematics/<model>/. Runs before story_scene."""
    from . import textures as T
    names = PEOPLE.get(map_id, ())
    converter = T.Tex3dsConverter(Path(tex3ds), Path(cache), 2) if names else None
    return {n: export_person(Path(game), n, Path(map_dir) / "cinematics" / n, converter) for n in names}


def export_model(game: Path, model: str, maps: set[int], dest: Path, converter) -> dict:
    from . import character as C, textures as T
    from .gamedir import detect_game, find_map_sources
    from .profiles import get_profile
    library = T.TextureLibrary()
    for code in sorted(maps):
        sources = find_map_sources(detect_game(game), map_name(code))
        for binder in sources.tpf_binders:
            library.add_binder(binder)
        for tpf in sources.loose_tpfs:
            library.add_loose_tpf(tpf)
    dest.mkdir(parents=True, exist_ok=True)
    for old in dest.glob("*"):
        old.unlink()
    C.convert_character(None, model, [], dest, converter, get_profile("low"), anim_ids=(), binders=_binders(game / "obj", model),
                        texture_source=lambda n: library.get(n).loader() if library.get(n) else None)
    files = sorted(dest.iterdir())
    return dict(model=model, dsa=(dest / f"{model}.dsa").stat().st_size,
                textures=sum(p.stat().st_size for p in files if p.suffix == ".t3x"), files=[p.name for p in files])


def convert(game, map_id: str, map_dir, scenes, cache=None, tex3ds=None, objs_from=None, converter=None) -> dict:
    """Export the missing models of `scenes` (.dst paths or bytes of the map `map_id`) to map_dir/cinematics/<model>/.
    `objs_from`: the converted map whose objs/ is looked at (default map_dir). -> report dict."""
    game, map_dir = Path(game), Path(map_dir)
    objs = Path(objs_from or map_dir) / "objs"
    have = {p.name for p in objs.iterdir() if p.is_dir()} if objs.is_dir() else set()
    made = objs.parent / "cinematics"                 # models of the pre-rendered or recorded scenes (the bell o1303) stay as they are
    if made.is_dir() and objs.parent.resolve() != map_dir.resolve():
        have |= {p.name for p in made.iterdir() if p.is_dir()}
    loaded = [load(s) for s in scenes]
    need = needed(loaded, have)
    if converter is None and need:
        from . import textures as T
        converter = T.Tex3dsConverter(Path(tex3ds), Path(cache), 2)
    models, failed, nothing = {}, {}, []
    for model, e in sorted(need.items()):
        try:
            models[model] = dict(export_model(game, model, e["maps"], map_dir / "cinematics" / model, converter),
                                 scenes=sorted(e["scenes"]), maps=sorted(e["maps"]), parts=sorted(e["parts"]))
        except Exception as ex:                  # one broken model must not stop the others
            if str(ex).endswith("no drawable meshes"):       # an object that is only collision or an effect's carrier
                nothing.append(model)
            else:
                failed[model] = f"{type(ex).__name__}: {ex}"
            for left in (map_dir / "cinematics" / model).glob("*"):
                left.unlink()
            (map_dir / "cinematics" / model).rmdir()
    return dict(map=map_id, scenes=[s["scene"] for s in loaded], models=models, nothing_to_draw=nothing, failed=failed)


def _angle(a, b) -> float:
    d = min(1.0, abs(sum(x * y for x, y in zip(a, b))))
    return math.degrees(2 * math.acos(d))


def piece_motion(scene: dict) -> dict[str, dict]:
    """Per map piece (kind Piece) of a scene: the most it moves / turns inside one cut (root rows against the cut's first row) and
    its offset from its MSB place (root rows are changes of it): max distance m, max angle degrees."""
    out: dict[str, dict] = {}
    for cut in scene["cuts"]:
        for p in cut["props"]:
            if p["kind"] != F.STORY_PROP_PIECE or not p["roots"]:
                continue
            r = p["roots"]
            move = max(math.dist(x[:3], r[0][:3]) for x in r)
            turn = max(_angle(x[3:], r[0][3:]) for x in r)
            off = max(math.hypot(*x[:3]) for x in r)
            tilt = max(_angle(x[3:], (0, 0, 0, 1)) for x in r)
            e = out.setdefault(p["part"], dict(map=p["map"], move=0.0, turn=0.0, offset=0.0, tilt=0.0, cuts=[]))
            e["move"], e["turn"] = max(e["move"], move), max(e["turn"], turn)
            e["offset"], e["tilt"] = max(e["offset"], off), max(e["tilt"], tilt)
            if move > 0.2 or turn > 5:
                e["cuts"].append(cut["cut"])
    return out


def mover(e: dict, metres: float = 0.2, degrees: float = 5.0) -> bool:
    return e["move"] > metres or e["turn"] > degrees


def piece_size(game: Path, part: str, map_code: int) -> list[float] | None:
    """Bounding box (x, y, z extent in m) of a piece's FLVER, None when its file is not found."""
    from soulstruct.flver import FLVER
    m = PIECE.match(part)
    map_id = map_name(map_code)
    path = Path(game) / "map" / map_id / f"{m.group(0) if m else part[:7]}A{map_id[1:3]}.flver.dcx"
    if not path.is_file():
        return None
    f = FLVER.from_path(path)
    lo, hi = f.bounding_box_min, f.bounding_box_max
    return [round(float(hi[i] - lo[i]), 2) for i in range(3)]


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--map-dir", type=Path, required=True)
    ap.add_argument("--scenes", type=Path, help="a folder with cutscene_*.dst, or one .dst")
    ap.add_argument("--people", action="store_true", help="the creatures of PEOPLE instead (before story_scene)")
    ap.add_argument("--cache", type=Path, required=True)
    ap.add_argument("--tex3ds", type=Path, required=True)
    ap.add_argument("--objs-from", type=Path, help="converted map dir whose objs/ decides what is missing")
    ap.add_argument("--report", type=Path)
    a = ap.parse_args(argv)
    if a.people:
        print(json.dumps(convert_people(a.game_dir, a.map, a.map_dir, a.cache, a.tex3ds)))
        return 0
    if a.scenes is None:
        ap.error("--scenes is needed")
    paths = sorted(a.scenes.glob("cutscene_*.dst")) if a.scenes.is_dir() else [a.scenes]
    report = convert(a.game_dir, a.map, a.map_dir, paths, a.cache, a.tex3ds, a.objs_from)
    if a.report:
        a.report.write_text(json.dumps(report, indent=1) + "\n")
    print(json.dumps({k: (v if k != "models" else sorted(v)) for k, v in report.items()}))
    return 1 if report["failed"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
