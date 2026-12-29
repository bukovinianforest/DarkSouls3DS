"""Production audio that untracked scripts made with tracked converter modules.

    burg-music  --game G --out DIR                         Undead Burg ambience.dsb, boss_music.dsb and gargoyle_music.dsb
    base-banks  --game G --record JSON --out DIR           Burg and Firelink sounds.dsb rebuilds
    additions   --game G --record JSON --bundle B --out DIR  bomb, resin and Homeward Bone events added
                                                           to every map bank of bundle B; an entry with
                                                           "maps" goes only to those maps (breakable props)
    map-sounds  --game G --bundle B --out DIR              every sound that a map's player, people, enemies,
                                                           objects, props and events ask for

The recorded inputs (sound_banks.json) are the cue ids, floor materials and FEV project lists that
production used; the sounds themselves come from the game's FEV/FSB files. Each command writes
<out>/maps/<map>/<file> in bundle layout.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

BURG = "m10_01_00_00"
ROOF_WIND_SOUND = 100100001
MAPS = ("m18_01_00_00", "m10_02_00_00", BURG)


def _player_armor(game: Path) -> int:
    """defenseMaterial of the default player's body armour, which selects the footstep variants."""
    from dsconv import player as P
    from dsconv.gameparam import scan_gameparam

    tables, _ = scan_gameparam(game)
    armor = P.resolve_equipment(tables, P.DEFAULT_PLAYER)[0]
    body = next(a for a in armor if tables["EquipParamProtector"].rows[a]["equipModelCategory"] == 2)
    return int(tables["EquipParamProtector"].rows[body]["defenseMaterial"])


def _cues(rows: list) -> set[tuple[int, int]]:
    return {(int(a), int(b)) for a, b in rows}


def burg_music(game: Path, out: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB

    from dsconv import ambience, music

    folder = out / "maps" / BURG
    folder.mkdir(parents=True)
    msb = MSB.from_path(game / "map" / "MapStudio" / f"{BURG}.msb")
    ambience.build_ambience(msb, game / "sound", ["frpg_m10", "frpg_sm10", "frpg_main"], folder / "ambience.dsb",
                            out / "cache" / "ambience")
    music.build_music(msb, game / "sound", ["frpg_sm10", "frpg_m10", "frpg_main"], folder / "boss_music.dsb",
                      out / "cache" / "music", entity=1013802)
    # Bell Gargoyles BGM: MSB sound event 1013800 (type 6, sound 100100000, "m100100000" in frpg_sm10).
    music.build_music(msb, game / "sound", ["frpg_sm10", "frpg_m10", "frpg_main"], folder / "gargoyle_music.dsb",
                      out / "cache" / "music", entity=1013800)
    # Roof wind: sound 100100001 ("a100100001") is played by seven type-0 events of the Burg MSB; only 1013801
    # (EMEVD 11015395 at flag 3) is toggled, the six others (entity -1) stay on. The Taurus music (type 6)
    # shares the id but is not in ambience.dsb. 1013801 is identified by its stored event name.
    from dsconv.gameplay import bell_gargoyles

    msb_wind = next(e for e in msb.sounds if int(e.entity_id) == bell_gargoyles.ROOF_WIND_ENTITY)
    wind = ambience.emitters_named(folder / "ambience.dsb", ROOF_WIND_SOUND, ambience.stored_name(msb_wind.name))
    if len(wind) != 1:
        raise RuntimeError(f"expected one roof-wind emitter (sound {ROOF_WIND_SOUND}, event 1013801) in the Burg ambience, found {len(wind)}")
    return {"ambience": (folder / "ambience.dsb").stat().st_size, "boss_music": (folder / "boss_music.dsb").stat().st_size,
            "gargoyle_music": (folder / "gargoyle_music.dsb").stat().st_size}


def base_banks(game: Path, record: dict, out: Path) -> dict:
    from dsconv.sound import build_sound_bank

    armor = _player_armor(game)
    report = {}
    for map_id, base in sorted(record["base"].items()):
        folder = out / "maps" / map_id
        folder.mkdir(parents=True)
        build_sound_bank(game / "sound", base["fevs"], _cues(base["cues"]), set(base["floors"]), armor,
                         folder / "sounds.dsb", out / "cache" / map_id)
        report[map_id] = {"cues": len(base["cues"]), "floors": len(base["floors"])}
    return report


def additions(game: Path, record: dict, bundle: Path, out: Path) -> dict:
    from dsconv.sound import add_missing_bank_events, build_sound_bank

    armor = _player_armor(game)
    built = []
    for add in record["additions"]:
        path = out / "additions" / f"{add['name']}-sounds.dsb"
        path.parent.mkdir(parents=True, exist_ok=True)
        build_sound_bank(game / "sound", add["fevs"], _cues(add["cues"]), set(add["floors"]),
                         armor if add["player_armor"] else 0, path, out / "cache" / add["name"])
        built.append((add["name"], add.get("maps"), path.read_bytes()))
    report = {}
    for map_id in MAPS:
        source = bundle / "maps" / map_id / "sounds.dsb"
        if not source.is_file():
            raise ValueError(f"{map_id} has no sounds.dsb to add to")
        data = source.read_bytes()
        for _name, maps, extra in built:
            if maps is not None and map_id not in maps:   # optional "maps": limit an addition to those maps
                continue
            data, _ = add_missing_bank_events(data, extra)
        folder = out / "maps" / map_id
        folder.mkdir(parents=True)
        (folder / "sounds.dsb").write_bytes(data)
        report[map_id] = {"bytes": [source.stat().st_size, len(data)]}
    return report


def map_sounds(game: Path, bundle: Path, out: Path) -> dict:
    """Every sound the player, the people, enemies, objects, props and event script of a map ask for and its bank lacks:
    the rule of the data-driven maps (dsconv.map_sounds), added to the recorded cues. As there, the bank is then marked as
    streamed, because its samples are too large for linear memory. A bank with samples of more than MAX_SECONDS (the
    Asylum's: the opening film, cues of up to 10 s on their frame) stays resident and gets the player's sounds only: its
    linear memory has no room for more."""
    from dsconv import formats as F, map_sounds as MS, story_scene
    from dsconv.pipeline import main_bank_cues
    from dsconv.sound import (LONG_SECONDS, MAX_SECONDS, TYPE_FLOOR, add_missing_bank_events, build_sound_bank, floor_material,
                              stream_bank)

    armor = _player_armor(game)
    report = {}
    for map_id in MAPS:
        source = bundle / "maps" / map_id
        base = (source / "sounds.dsb").read_bytes()
        bank = F.read_container(base, F.SOUND_MAGIC, F.SOUND_VERSION)
        samples = bank.section("SSMP", F.SOUND_SAMPLE)
        # A second run finds its own mark: by then the bank may hold samples of up to LONG_SECONDS.
        streamed = (bool(bank.section("SINF", F.SOUND_INFO)[0][4] & F.SOUND_BANK_STREAMED)
                    or all(s[2] <= MAX_SECONDS * s[3] for s in samples))
        player = source / "chars" / "c0000"
        own, cues, models = MS.cues(source, player)
        if not streamed:
            left = cues - MS.player_cues(player)[1]
            cues, models = cues - left, set()
        cues, fevs = main_bank_cues(map_id, cues, MS.projects(map_id, models))
        if streamed:                       # and what the scenes of the map play (dsconv.story_scene)
            cues = cues | story_scene.scene_sounds(game, map_id)
            fevs = [*fevs, *(p for p in story_scene.sound_projects(game, map_id) if p not in fevs)]
        triangles = F.read_collision((source / "collision.dsc").read_bytes()).section("CTRI", F.COLL_TRIANGLE)
        floors = {floor_material(t[4]) for t in triangles}
        path = out / "all" / f"{map_id}.dsb"
        built = build_sound_bank(game / "sound", fevs, cues, floors, armor, path, out / "cache",
                                 LONG_SECONDS if streamed else MAX_SECONDS)
        data, added = add_missing_bank_events(base, path.read_bytes())
        if streamed:
            data = stream_bank(data, {c for c in own if c[0] != TYPE_FLOOR}, MS.KEEP_BYTES)
        folder = out / "maps" / map_id
        folder.mkdir(parents=True)
        (folder / "sounds.dsb").write_bytes(data)
        report[map_id] = {"bytes": [len(base), len(data)], "added": added["added_keys"], "streamed": streamed,
                          "without_definition": built["missing"], "left_out": [] if streamed else sorted(left)}
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("command", choices=("burg-music", "base-banks", "additions", "map-sounds"))
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--record", type=Path)
    parser.add_argument("--bundle", type=Path)
    args = parser.parse_args()
    if args.out.exists():
        raise SystemExit(f"{args.out} exists; choose a fresh output")
    record = json.loads(args.record.read_text(encoding="utf-8")) if args.record else None
    if args.command == "burg-music":
        report = burg_music(args.game, args.out)
    elif args.command == "base-banks":
        report = base_banks(args.game, record, args.out)
    elif args.command == "map-sounds":
        report = map_sounds(args.game, args.bundle, args.out)
    else:
        report = additions(args.game, record, args.bundle, args.out)
    print(json.dumps(report, sort_keys=True))


if __name__ == "__main__":
    main()
