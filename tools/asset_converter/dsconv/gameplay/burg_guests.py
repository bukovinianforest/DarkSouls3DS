"""The enemies of the Undead Burg that only the event script brings: the six who climb over the parapets (11015250), the one
who kicks the burning barrel (11010120) and the one behind the boxes (11015110). encounters.dse has their rows
(people.Residents.foes). Their models are the Burg's own soldiers, which its module keeps loaded, so they join those files:
one placement each, and the clips the script names for them. Running it again changes nothing.

    python -m dsconv.gameplay.burg_guests --game-dir <game> --map-dir <data>/maps/m10_01_00_00 --tex3ds <tex3ds> --cache <dir>
"""
from __future__ import annotations

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

from .. import coords, emevd as V, formats as F
from ..animation_patch import append_animations
from ..gamedir import map_file
from .bounce_clips import retrack

MAP = "m10_01_00_00"
SOLDIERS = ("c2500", "c2540", "c2550")      # map_encounters.h visitsModel


def script_clips(events: dict, entities: set[int]) -> dict[int, set[int]]:
    out: dict[int, set[int]] = {e: set() for e in entities}
    for inst in V.instances(events):
        for i in events[inst.event].resolved(inst.args):
            if i.kind in V.CLIPS and i.int(V.CLIPS[i.kind][0]) in entities:
                out[i.int(V.CLIPS[i.kind][0])] |= {c for at in V.CLIPS[i.kind][1] if (c := i.int(at)) >= 0}
    return out


def export(game: Path, map_dir: Path, tex3ds: Path, cache: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    from ..character import convert_character
    from ..gameparam import npc_display_mask, scan_gameparam
    from ..profiles import get_profile
    from ..textures import Tex3dsConverter
    from ..validate import validate_character_bytes
    from . import people
    npcs = scan_gameparam(game)[0]["NpcParam"].rows
    guests = [c for c in MSB.from_path(game / map_file(MAP)).characters
              if int(c.entity_id) in people.RESIDENTS[MAP].foes and c.model.name in SOLDIERS]
    wanted = script_clips(V.load(V.script_path(game, MAP)), {int(c.entity_id) for c in guests})
    report = {}
    with TemporaryDirectory() as work:
        for model in SOLDIERS:
            path = map_dir / "chars" / model / f"{model}.dsa"
            data = path.read_bytes()
            base = F.read_character(data)
            here = {row[0].split(b"\0")[0].decode() for row in base.section("INST", F.CHAR_INSTANCE)}
            fresh = [c for c in guests if c.model.name == model and c.name not in here]
            lost = set().union(*(wanted[int(c.entity_id)] | ({int(c.default_animation)} - {-1}) for c in guests
                                 if c.model.name == model)) - {row[0] for row in base.section("ANIM", F.CHAR_ANIM)}
            if lost:
                donor = Path(work) / model
                convert_character(game / "chr", model, [], donor, Tex3dsConverter(tex3ds, cache, 4), get_profile("low"),
                                  tuple(sorted(lost)))
                converted = F.read_character((donor / path.name).read_bytes())
                data = append_animations(data, retrack(base, converted), tuple(sorted(lost)))
            if fresh:
                rows = b"".join(F.CHAR_INSTANCE.pack(
                    F.fixed_str(c.name, 32), *coords.game_point_to_runtime(c.translate), coords.game_yaw_to_runtime(c.rotate.y),
                    *(sum(1 << (b % 32) for b in c.draw_groups.enabled_bits if b // 32 == k) for k in range(4)), int(c.entity_id),
                    npc_display_mask(npcs[int(c.character_id)]) | 0x80000000) for c in fresh)
                old = F.read_character(data)
                writer = F.ContainerWriter(F.CHAR_MAGIC, old.version)
                for tag in old.sections:
                    payload, count = old.section(tag)
                    writer.add_section(tag, payload + rows if tag == "INST" else payload, count + len(fresh) * (tag == "INST"))
                data = writer.build()
            if lost or fresh:
                if errors := validate_character_bytes(data, path.parent)["errors"]:
                    raise ValueError(f"{model}: {errors}")
                part = path.with_suffix(".tmp")  # never into the file: it may be a hard link of another bundle's
                part.write_bytes(data)
                part.replace(path)
            report[model] = dict(placed=[c.name for c in fresh], clips=sorted(lost))
    return report


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game-dir", "map-dir", "tex3ds", "cache"):
        ap.add_argument(f"--{name}", type=Path, required=True)
    a = ap.parse_args(argv)
    print(export(a.game_dir, a.map_dir, a.tex3ds, a.cache))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
