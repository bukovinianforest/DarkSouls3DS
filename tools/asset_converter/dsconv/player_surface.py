"""Give the player's models of a finished bundle the surface this converter makes now, and nothing else.

    python -m dsconv.player_surface --game-dir <DSR> --data <data root> --tex3ds <tex3ds> --work <dir> [--jobs N] [--only "c0000*"]

chars/c0000 and a map's own c0000 hold the body in every face and hair, the weapon and armour packs and the moving
weapons, most of them with clips that other steps have added to. Their triangles are the only thing replaced here:
the skeleton, the textures and the materials with their display bits have to come out the same, else it is an error and
no file changes. Files are written anew, never through a hard link; a second run changes nothing.
"""
from __future__ import annotations

import argparse
import os
import re
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from . import formats as F
from .validate import validate_character_bytes

SURFACE = ("INFO", "TEXT", "MATL", "SBAT", "LOD1", "BSP1", "VDAT")
_BODY = re.compile(r"c0000(?:_f(\d+))?(?:_h([01]))?$")
_shared: dict = {}


def resurface(old: bytes, new: bytes) -> bytes:
    """`old` with the surface of `new`, a conversion of the same model."""
    a, b = F.read_character(old), F.read_character(new)
    for tag in ("BONE", "TEXT", "MATL"):
        if a.section(tag) != b.section(tag):
            raise ValueError(f"more than the surface would change: {tag}")
    if F.CHAR_INFO.unpack(a.section("INFO")[0])[:3] != F.CHAR_INFO.unpack(b.section("INFO")[0])[:3]:
        raise ValueError("more than the surface would change: the animated bones")
    w = F.ContainerWriter(F.CHAR_MAGIC, a.version)
    for tag in dict.fromkeys((*a.sections, *SURFACE)):
        source = b if tag in SURFACE else a
        if tag in source.sections:
            w.add_section(tag, *source.section(tag))
    return w.build()


def _start(game_dir: Path, tex3ds: Path, work: Path) -> None:
    from .gameparam import scan_gameparam
    from .textures import Tex3dsConverter
    _shared.update(game=game_dir, tables=scan_gameparam(game_dir)[0], textures=Tex3dsConverter(tex3ds, work / "cache", 1))


def _convert(stem: str, out: Path) -> Path:
    """The model of <stem>.dsa, converted into `out`."""
    from .profiles import get_profile
    game, tables, textures, low = _shared["game"], _shared["tables"], _shared["textures"], get_profile("low")
    out.mkdir(parents=True, exist_ok=True)
    body, base = _BODY.match(stem), out.parent / "c0000" / "c0000.dsa"
    if body:
        from .player import DEFAULT_PLAYER, convert_player
        convert_player(game, tables, DEFAULT_PLAYER, out, textures, low, anim_ids=(), hair=int(body[2] or 0), face=int(body[1] or 0))
        return out / "c0000.dsa"
    kind, number = stem[:2], int(re.sub(r"^\D+", "", stem))
    if kind == "ar":
        from .armor_packs import convert_armor_pack
        return convert_armor_pack(game, tables, number, out, textures, low, base_dsa=base)
    if kind == "we":
        from .weapon_rigs import convert_weapon_rig
        return convert_weapon_rig(game, number, out, textures, low)
    from .weapon_packs import convert_weapon_pack
    return convert_weapon_pack(game, tables, number, out, textures, low, base_dsa=base)


def apply(game_dir: Path, data: Path, tex3ds: Path, work: Path, jobs: int, only: str = "*") -> dict:
    files: dict[str, list[Path]] = {}
    for folder in (data / "chars" / "c0000", *sorted(data.glob("maps/*/chars/c0000"))):
        for path in sorted(folder.glob(f"{only}.dsa")):
            if F.read_character(path.read_bytes()).section("SBAT")[1]:  # a pack of clips alone has no surface
                files.setdefault(path.stem, []).append(path)
    before = after = changed = 0
    with ProcessPoolExecutor(jobs, initializer=_start, initargs=(game_dir, tex3ds, work)) as pool:
        first = {"c0000": pool.submit(_convert, "c0000", work / "c0000")}  # the packs are checked against its skeleton
        first["c0000"].result()
        made = first | {stem: pool.submit(_convert, stem, work / stem) for stem in files if stem != "c0000"}
        ready = []
        for stem, paths in files.items():
            source = made[stem].result()
            new = source.read_bytes()
            for path in paths:
                old = path.read_bytes()
                try:
                    result = resurface(old, new)
                    errors = validate_character_bytes(result, path.parent)["errors"]
                    if errors:
                        raise ValueError("; ".join(errors[:3]))
                except ValueError as error:
                    raise ValueError(f"{path}: {error}") from None
                before, after = before + len(old), after + len(result)
                if result != old:
                    ready.append((path, result))
    for path, result in ready:
        temporary = path.with_suffix(".new")
        temporary.write_bytes(result)
        os.replace(temporary, path)
        changed += 1
    return dict(models=len(files), files=sum(map(len, files.values())), changed=changed, bytes_before=before, bytes_after=after)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    for name in ("game-dir", "data", "tex3ds", "work"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--only", default="*", help="names of the .dsa files to renew, without the suffix (a glob)")
    a = parser.parse_args()
    print(apply(a.game_dir, a.data, a.tex3ds, a.work, a.jobs, a.only))


if __name__ == "__main__":
    main()
