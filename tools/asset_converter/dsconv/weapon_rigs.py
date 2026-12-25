"""Animated weapon models: chars/c0000/we_<equipModelId>.dsa, one per model of a bow, crossbow or whip.

These weapons bend: parts/WP_A_<model>.partsbnd holds a skeleton of 6 to 23 bones and clips named after the
player clip they accompany (a81_5500: the Short Bow's limbs and string while the player plays a81_5500). Each
becomes an ordinary DSA1 character file with its own skeleton, meshes and clips; clip ids are the player's
(group*10000 + id), and id 0 is the rest pose (a00_0000, else the bind pose). The runtime
(weapon_rig.cpp) evaluates the clip of the player's action at the player's time and places the result on the
hand bone, in the DS1 part frame of player.held_part_rotations.

The file keeps only the clips the port plays: those of weapon_packs.pack_clip_ids. A whip's hit volumes run
between its dummies 100, 130, 110 and 120 (AtkParam_Pc 4300xxx hit0..hit3), which hang on different bones, so
the file stores these dummies.
"""
from __future__ import annotations

from pathlib import Path
from types import SimpleNamespace

from . import formats as F
from .gameplay.weapon_class_source import WEAPONS, WHIP_GROUP, packs, rig_model
from .weapon_packs import pack_clip_ids

REST_CLIP = 0                         # a00_0000
WHIP_DUMMIES = (100, 110, 120, 130)


def rig_models() -> dict[int, tuple[int, ...]]:
    """equipModelId -> weapon ids, for every shipped weapon with an animated model, ascending."""
    models: dict[int, list[int]] = {}
    for weapons in packs().values():
        for weapon in weapons:
            if rig_model(weapon):
                models.setdefault(rig_model(weapon), []).append(weapon)
    return {m: tuple(sorted(models[m])) for m in sorted(models)}


def rig_name(model: int) -> str:
    return f"we_{model:04d}"


def is_whip(model: int) -> bool:
    return any(WEAPONS[w].motion == WHIP_GROUP for w in rig_models()[model])


def rig_clip_ids(model: int) -> list[int]:
    """The player clips during which this model may move, and the rest clip."""
    from .gameplay.weapon_class_source import pack_id
    return [REST_CLIP] + sorted({c for w in rig_models()[model] for c in pack_clip_ids(pack_id(w))})


def convert_weapon_rig(game_root: Path, model: int, out_dir: Path, tex_conv, profile) -> Path:
    """Write out_dir/we_<model>.dsa and its textures; return its path."""
    from . import character as CH
    from .player import PLAYER_MIN_TEXTURE_PX
    from soulstruct.containers import Binder, TPF
    part = f"WP_A_{model:04d}"
    entries = Binder.from_path(game_root / "parts" / f"{part}.partsbnd.dcx").entries
    named = lambda suffix: [e for e in entries if e.name.replace("\\", "/").rsplit("/", 1)[-1].lower() == f"{part}{suffix}".lower()]
    (mesh,), (clips,) = named(".flver"), named(".anibnd")
    anibnd = Binder.from_bytes(clips.data)
    have = {CH._anim_id(e.name) for e in anibnd.entries if e.name.lower().endswith(".hkx")}
    ids = [c for c in rig_clip_ids(model) if c in have]
    if len(ids) < 3:
        raise ValueError(f"{part}: its clips follow none of the player's {rig_clip_ids(model)}")
    # Its own TAE (sounds and effects of a few models) is not played.
    motions = SimpleNamespace(entries=[e for e in anibnd.entries if not e.name.lower().endswith(".tae")])
    binders = SimpleNamespace(anibnd=motions, flver=bytes(mesh.data), game_root=game_root, parts=[],
                              tpfs=[TPF.from_bytes(e.data) for e in entries if e.name.lower().endswith(".tpf")])
    binders.extra_dummy_refs = WHIP_DUMMIES if is_whip(model) else ()
    name = rig_name(model)
    result = CH.convert_character(None, name, [], out_dir, tex_conv, profile, tuple(ids), binders=binders,
                                  min_texture_px=PLAYER_MIN_TEXTURE_PX, detail="own")
    path = out_dir / f"{name}.dsa"
    written = [a[0] for a in F.read_character(path.read_bytes()).section("ANIM", F.CHAR_ANIM)]
    if written != ids or result.stats["skipped_meshes"]:
        path.unlink()
        raise ValueError(f"{part}: clips {written} of {ids}, skipped meshes {result.stats['skipped_meshes']}")
    return path


def convert_weapon_rigs(game_root: Path, out_dir: Path, tex_conv, profile) -> list[Path]:
    """Write every animated weapon model into out_dir (chars/c0000); return their paths."""
    return [convert_weapon_rig(game_root, model, out_dir, tex_conv, profile) for model in rig_models()]
