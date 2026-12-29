"""The bodies of the three maps with a hand-written module.

Their conversion leaves out skinned objects, so a corpse with an item was a glow over an empty floor. This converts those
objects alone, in the pose the MSB gives them (posed_objects), and appends them to the finished scene.dsm: every body in a
cell of its own, with its bytes, textures and materials as convert.py wrote them. The light needs nothing: lighting.dsl
names every part of the MSB. Runs in place on <converted>/maps/<map>, after `breakables`.

    python -m dsconv.posed_bodies --game-dir <game> --map m10_01_00_00 --map-dir <maps>/m10_01_00_00 --work <dir> --tex3ds <tex3ds>
"""
from __future__ import annotations

import argparse
import json
import os
import struct
import subprocess
import sys
import zlib
from pathlib import Path

from . import breakable_pack, formats as F, map_seams
from .adjacent_visuals import repack
from .gamedir import map_file

MODELS = ("o0500", "o0502", "o0504")
NO_TEXTURE = 65535
# m18_01: o0500_0000 is an actor (it falls into the cell), 1811650 lies there on the second visit only (EMEVD 11810350).
# The starting equipment lies on one body per class at each of three places, all but the player's own disabled (EMEVD
# 11810400): the bodies of a place are alike, so one stands for them. The third place has one for the classes that get a
# third item (asylum_module.cpp hides it from the others).
LEFT_OUT = {"m18_01_00_00": {"o0500_0000", "o0500_0008", *(f"o0500_{n:04d}" for n in (*range(24, 33), *range(34, 43), 44, 45, 46))}}


def bodies(msb, map_id: str) -> list[str]:
    return [p.name for p in msb.objects if p.model is not None and p.model.name in MODELS and int(p.default_animation) >= 0
            and p.name not in LEFT_OUT.get(map_id, ())]


def append(scene: bytes, added: bytes, names: list[str]) -> tuple[bytes, dict[str, str], list[str]]:
    """(scene with the chunks of the parts `names` of `added`, textures of `added` it needs: name there -> name here,
    the parts it does not hold: their clip is not in the model)."""
    a = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    b = F.read_container(added, F.SCENE_MAGIC, F.SCENE_VERSION)
    rows = {tag: list(a.section(tag, fmt)) for tag, fmt in (("TEXT", F.TEXTURE_ENTRY), ("MATL", F.MATERIAL), ("PART", F.PART),
                                                            ("CHNK", F.CHUNK), ("BTCH", F.BATCH))}
    cells = [list(c) for c in a.section("CELL", F.CELL)]
    refs = [t for t, in a.section("TREF", struct.Struct("<H"))]
    blobs = [tuple(scene[c[3 + lod]:c[3 + lod] + c[5 + lod]] for lod in (0, 1)) for c in cells]
    have = {p[0] for p in rows["PART"]}
    textures, materials, taken = {}, {}, {}
    b_text, b_matl, b_part = b.section("TEXT", F.TEXTURE_ENTRY), b.section("MATL", F.MATERIAL), b.section("PART", F.PART)
    b_cells, b_batches = b.section("CELL", F.CELL), b.section("BTCH", F.BATCH)

    def texture(t: int) -> int:
        if t == NO_TEXTURE:
            return t
        if t not in textures:
            row = b_text[t]
            name = row[0].split(b"\0")[0].decode()
            here = name if name.startswith("__") else f"{name[:26]}_body"
            taken[name] = here
            row = (F.fixed_str(here, 32), *row[1:])
            same = [i for i, x in enumerate(rows["TEXT"]) if x[0] == row[0]]
            textures[t] = same[0] if same else len(rows["TEXT"])
            if not same:
                rows["TEXT"].append(row)
        return textures[t]

    def material(m: int) -> int:
        if m not in materials:
            row = b_matl[m]
            row = (*(texture(t) for t in row[:3]), *row[3:])
            if row not in rows["MATL"]:
                rows["MATL"].append(row)
            materials[m] = rows["MATL"].index(row)
        return materials[m]

    parts, found = {}, set()
    for chunk in b.section("CHNK", F.CHUNK):
        name = b_part[chunk[19]][0].split(b"\0")[0].decode()
        if name not in names:
            continue
        found.add(name)
        if b_part[chunk[19]][0] in have:
            raise ValueError(f"{name} is in the scene already")
        if name not in parts:
            parts[name] = len(rows["PART"])
            rows["PART"].append(b_part[chunk[19]])
        cell = b_cells[chunk[16]]
        chunk, pair, vertex_bytes, used, levels = list(chunk), [], [], set(), []
        for lod, at in ((0, 17), (1, 23)):
            batches = [list(x) for x in b_batches[chunk[at]:chunk[at] + chunk[at + 1]]]
            start, blob, moved = cell[3 + lod], bytearray(), {}
            for row in batches:
                key = tuple(row[i] for i in (3, 4, 1))
                if key not in moved:
                    blob += bytes(-len(blob) % 16)
                    moved[key] = len(blob)
                    blob += added[start + row[3]:start + row[3] + row[4] * F.VERTEX_STRIDE[row[1]]]
                row[3] = moved[key]
            blob += bytes(-len(blob) % 16)
            vertex_bytes.append(len(blob))
            for row in batches:
                blob += bytes(-len(blob) % 4)
                offset, row[5] = row[5], len(blob)
                blob += added[start + offset:start + offset + row[6] * 2]
                row[0] = material(row[0])
                used.update(t for t in rows["MATL"][row[0]][:3] if t != NO_TEXTURE)
            blob += bytes(-len(blob) % 16)
            pair.append(bytes(blob))
            levels.append((len(rows["BTCH"]), len(batches)))
            rows["BTCH"] += map(tuple, batches)
        chunk[16], chunk[17:19], chunk[19], chunk[23:25] = len(cells), levels[0], parts[name], levels[1]
        cells.append([cell[0], cell[1], cell[2], 0, 0, *map(len, pair), *map(zlib.crc32, pair),
                      *vertex_bytes, *chunk[:6], len(rows["CHNK"]), 1, len(refs), len(used)])
        refs += sorted(used)
        rows["CHNK"].append(tuple(chunk))
        blobs.append(tuple(pair))
    if not found:
        raise ValueError("none of the bodies was converted")
    if max(len(rows[t]) for t in ("TEXT", "MATL", "PART")) > NO_TEXTURE:
        raise ValueError("the scene holds too many textures, materials or parts")
    sections = {tag: a.section(tag) for tag in a.sections}
    info = list(a.section("INFO", F.MAP_INFO)[0])
    info[19] = sum(c[22] for c in rows["CHNK"])
    sections["INFO"] = (F.MAP_INFO.pack(*info), 1)
    for tag, fmt in (("TEXT", F.TEXTURE_ENTRY), ("MATL", F.MATERIAL), ("PART", F.PART), ("CHNK", F.CHUNK), ("BTCH", F.BATCH)):
        sections[tag] = (b"".join(fmt.pack(*r) for r in rows[tag]), len(rows[tag]))
    sections["CELL"] = (b"".join(F.CELL.pack(*c) for c in cells), len(cells))      # repack fills in the offsets
    sections["TREF"] = (struct.pack(f"<{len(refs)}H", *refs), len(refs))
    if "CCTX" in sections:                       # no context of a neighbour: a piece of the map itself
        old, count = a.section("CCTX")
        sections["CCTX"] = (old + bytes(4 * (len(rows["CHNK"]) - count)), len(rows["CHNK"]))
    return repack(cells, sections, blobs, a.version), taken, sorted(set(names) - found)


def export(game: Path, map_id: str, map_dir: Path, work: Path, tex3ds: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    from .validate import validate_scene_bytes
    names = bodies(MSB.from_path(game / map_file(map_id)), map_id)
    convert = Path(__file__).resolve().parents[1] / "convert.py"
    subprocess.run([sys.executable, str(convert), "--game-dir", str(game), "--map", map_id, "--quality", "low", "--characters", "",
                    "--player", "", "--no-markers", "--posed-objects", "--only-objects", ",".join(names), "--out", str(work),
                    "--cache", str(work / "cache"), "--jobs", "4"],
                   check=True, stdout=subprocess.DEVNULL, env={**os.environ, "PATH": f"{tex3ds.resolve().parent}{os.pathsep}{os.environ['PATH']}"})
    built, = work.glob(f"low/sdmc/3ds/*/maps/{map_id}/scene.dsm")
    before = (map_dir / "scene.dsm").read_bytes()
    after, taken, unposed = append(before, built.read_bytes(), names)
    problems = [p for p in validate_scene_bytes(after)["errors"] if not p.startswith("INFO")]
    if problems:
        raise ValueError(f"{map_id}: {problems[:5]}")
    for there, here in taken.items():
        source = built.parent / "textures" / f"{there}.t3x"
        if source.is_file():
            map_seams.store(map_dir / "textures" / f"{here}.t3x", source.read_bytes())
    props = map_dir / "breakables.dbk"
    if props.is_file():
        map_seams.store(props, breakable_pack.rebind(props.read_bytes(), (before, after)))
    map_seams.store(map_dir / "scene.dsm", after)
    return dict(map=map_id, bodies=len(names) - len(unposed), without_pose=unposed, textures=sorted(taken.values()), added_bytes=len(after) - len(before))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--map", required=True)
    for name in ("game-dir", "map-dir", "work", "tex3ds"):
        ap.add_argument(f"--{name}", type=Path, required=True)
    a = ap.parse_args(argv)
    print(json.dumps(export(a.game_dir, a.map, a.map_dir, a.work, a.tex3ds)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
