"""The clips an enemy plays when its blow bounces off a shield (a00_3500, a00_3501), added to a map's characters.

Only enemies with a blow a shield can turn away get them: AtkParam_Npc guardAtkRate up to the strongest shield's
guardBaseRepel (native 0x329280; dsconv.gameplay.impact). Fewer keys than the other clips have (animation_patch.thin_animations): they
are seen seldom and lie in memory always. Characters that are people play the player's clips and are left alone. Running
it again changes nothing.

    python -m dsconv.gameplay.bounce_clips --game-dir <game> --map-dir <data>/maps/<map> --tex3ds <tex3ds> --cache <dir>
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from .. import formats as F
from ..animation_patch import append_animations, thin_animations

CLIPS = (3500, 3501)
KEYS_PER_SECOND, STILL_METRES = 15.0, 0.012


def strongest_shield(weapon_rows: dict) -> int:
    return max(int(r["guardBaseRepel"]) for r in weapon_rows.values() if int(r["enableGuard"]))


def bounces(character, atk_rows: dict, shield: int) -> bool:
    """Whether one of the character's blows can be turned away by a shield of this strength."""
    if "ATK1" not in character.sections:
        return False
    for row in character.section("ATK1", F.CHAR_ATTACK):
        atk = atk_rows.get(row[2]) if row[3] == 0 else None
        if atk is not None and 0 < int(atk["guardAtkRate"]) <= shield and not int(atk["disableGuard"]):
            return True
    return False


def retrack(base, converted) -> bytes:
    """`converted` with the INFO and BONE of `base`: its keys in the order of the base's tracks, matched by bone name."""
    def tracks(c):
        return {b[-1] if isinstance(b[-1], bytes) else next(v for v in b if isinstance(v, bytes)): b[1]
                for b in c.section("BONE", F.CHAR_BONE) if b[1] >= 0}
    mine, theirs = tracks(base), tracks(converted)
    count, old = base.section("INFO", F.CHAR_INFO)[0][2], converted.section("INFO", F.CHAR_INFO)[0][2]
    if not mine.keys() <= theirs.keys():
        raise ValueError(f"bones without a track: {sorted(mine.keys() - theirs.keys())[:4]}")
    order = [0] * count
    for name, track in mine.items():
        order[track] = theirs[name]
    keys = np.frombuffer(converted.section("KEYS")[0], "<i2").reshape(-1, old, 8)[:, order].tobytes()
    anims = []
    for row in converted.section("ANIM", F.CHAR_ANIM):
        row = list(row)
        row[6] = row[6] // old * count
        anims.append(F.CHAR_ANIM.pack(*row))
    replaced = {"INFO": base.section("INFO"), "BONE": base.section("BONE"), "KEYS": (keys, len(keys) // F.ANIM_KEY.size),
                "ANIM": (b"".join(anims), len(anims))}
    writer = F.ContainerWriter(F.CHAR_MAGIC, base.version)
    for tag in converted.sections:
        writer.add_section(tag, *replaced.get(tag, converted.section(tag)))
    return writer.build()


def add(game: Path, path: Path, converter, work: Path, tables: dict, shield: int) -> tuple[int, ...]:
    """The clips added to one converted character."""
    from ..character import convert_character
    from ..profiles import get_profile
    data = path.read_bytes()
    base = F.read_character(data)
    have = {row[0] for row in base.section("ANIM", F.CHAR_ANIM)}
    if not bounces(base, tables["AtkParam_Npc"].rows, shield):
        return ()
    donor = work / path.stem / f"{path.stem}.dsa"
    if not donor.exists():
        convert_character(game / "chr", path.stem, [], donor.parent, converter, get_profile("low"), CLIPS)
    converted = F.read_character(donor.read_bytes())
    fresh = tuple(sorted({r[0] for r in converted.section("ANIM", F.CHAR_ANIM)} & set(CLIPS) - have))
    if fresh:
        merged = append_animations(data, retrack(base, converted), fresh)
        fresh_file = path.with_suffix(".tmp")       # never into the file: it may be a hard link of another bundle's
        fresh_file.write_bytes(thin_animations(merged, KEYS_PER_SECOND, STILL_METRES, fresh))
        fresh_file.replace(path)
    return fresh


def main(argv=None) -> int:
    from ..gameparam import scan_gameparam
    from ..textures import Tex3dsConverter
    ap = argparse.ArgumentParser(description="the enemies' clips of a blow that bounces off a shield")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map-dir", type=Path, action="append", required=True)
    ap.add_argument("--tex3ds", type=Path, required=True)
    ap.add_argument("--cache", type=Path, required=True)
    args = ap.parse_args(argv)
    tables = scan_gameparam(args.game_dir)[0]
    shield = strongest_shield(tables["EquipParamWeapon"].rows)
    converter = Tex3dsConverter(args.tex3ds, args.cache, 4)
    with TemporaryDirectory() as work:
        for map_dir in args.map_dir:
            for path in sorted((map_dir / "chars").glob("c*/c*.dsa")):
                if re.fullmatch(r"c(?!0000)\d{4}", path.stem) and path.stem == path.parent.name:
                    fresh = add(args.game_dir, path, converter, Path(work), tables, shield)
                    if fresh:
                        print(f"{map_dir.name} {path.stem}: {fresh}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
