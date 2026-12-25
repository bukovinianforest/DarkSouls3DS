"""Characters that speak by their own talk scripts on a map with a hand-written module (gameplay/events/talk_script.h).

    python -m dsconv.gameplay.talkers --game-dir <DSR> --map-dir <maps/m10_01_00_00> --cache <dir> --tex3ds <tex3ds>

Adds to a converted map: the character's model with the animation its placement plays, talk.dtk with its script, and its
voices beside those the map's dialogue_voice.dsb already has. The characters of the other maps come with their enemies
(gameplay.map_encounters), which calls `speech` for their scripts and voices.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from .. import character as C, textures as T
from ..dialogue_voice import bound_voices, build_voices
from ..gameparam import scan_gameparam
from ..pipeline import _draw_groups
from ..profiles import PROFILES
from ..validate import validate_ambience_bytes, validate_character_bytes
from . import npc_data as N, talk_scripts
from .sources import Sources

# map -> entities that speak, the dialogue file the map's voices were built from, the FEV projects of the voices.
MAPS = {"m10_01_00_00": ((6190,), "solaire.odlg", ("frpg_sm10",))}


def speech(game: Path, map_id: str, map_dir: Path, talks: list[int], cache: Path) -> dict:
    """talk.dtk and dialogue_voice.dsb of a map whose characters speak by these scripts; the voices also hold the
    sound of the player's death, which every map needs, and those of the dialogue file a hand-written module still reads."""
    src = Sources.open(game)
    report, voices = {}, []
    if talks:
        data, report = talk_scripts.build(game, map_id, talks)
        (map_dir / "talk.dtk").write_bytes(data)
        voices = report["voices"]
    else:
        (map_dir / "talk.dtk").unlink(missing_ok=True)
    out = map_dir / "dialogue_voice.dsb"
    projects = [p.stem for p in sorted((src.root / "sound").glob("f*_sm*.fev"))]
    bound = bound_voices(src.root / "sound", projects, voices)
    dialogue = map_dir / MAPS[map_id][1] if map_id in MAPS else None
    bank = build_voices(dialogue, src.root / "sound", projects, out, cache / "voices", extra_ids=bound, death_cue=True)
    errors = validate_ambience_bytes(out.read_bytes())["errors"]
    if errors:
        raise ValueError(errors)
    return dict(talk=report, voices=len(bank["voices"]), voice_bytes=out.stat().st_size,
                silent=sorted(set(voices) - bound))


def convert(game: Path, map_dir: Path, cache: Path, tex3ds: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    map_id = map_dir.name
    entities, dialogue, projects = MAPS[map_id]
    src = Sources.open(game)
    msb = MSB.from_path(src.path(f"map/MapStudio/{map_id}.msb"))
    placements = {p["entity"]: p for p in N.character_placements(msb) if p["entity"] in entities}
    parts = {p.name: p for p in msb.characters}
    tables, _ = scan_gameparam(src.root)
    textures = T.Tex3dsConverter(tex3ds, cache / "textures", 4)
    report = {}
    for entity in entities:
        p = placements[entity]
        groups = tuple(_draw_groups(parts[p["msb_part"]]))
        mask = N.npc_facts(tables, p["npc_param"])["display_mask"]
        instance = (p["msb_part"], p["position_runtime"], p["yaw_runtime_rad"], groups, entity, mask)
        out = map_dir / "chars" / p["model"]
        clip = p["default_animation"] or 0
        result = C.convert_character(src.root / "chr", p["model"], [instance], out, textures, PROFILES["low"], (clip,),
                                     min_texture_px=64)
        check = validate_character_bytes((out / f"{p['model']}.dsa").read_bytes(), out)
        if check["errors"]:
            raise ValueError(check["errors"])
        report[p["model"]] = dict(entity=entity, talk=p["talk_id"], clip=clip, position=p["position_runtime"],
                                  yaw=p["yaw_runtime_rad"], draw_groups=groups, stats=result.stats)
    data, talk = talk_scripts.build(game, map_id, [placements[e]["talk_id"] for e in entities])
    (map_dir / "talk.dtk").write_bytes(data)
    voices = build_voices(map_dir / dialogue, src.root / "sound", list(projects), map_dir / "dialogue_voice.dsb",
                          cache / "voices", extra_ids=talk["voices"], death_cue=True)
    errors = validate_ambience_bytes((map_dir / "dialogue_voice.dsb").read_bytes())["errors"]
    if errors:
        raise ValueError(errors)
    report["talk"], report["voices"] = talk, len(voices["voices"])
    return report


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="speaking characters of a map with a hand-written module")
    for name in ("game-dir", "map-dir", "cache", "tex3ds"):
        ap.add_argument("--" + name, type=Path, required=True)
    a = ap.parse_args(argv)
    a.cache.mkdir(parents=True, exist_ok=True)
    print(json.dumps(convert(a.game_dir, a.map_dir, a.cache, a.tex3ds), default=str))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
