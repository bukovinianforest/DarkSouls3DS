"""Armor packs: chars/c0000/ar_<armor id>.dsa, one mesh-only DSA1 per pack armor piece.

The player's 64-bit display mask has no room left for more baked armor, so the pieces of
player.PLAYER_PACK_ARMOR are not in c0000.dsa. Each is converted on the c0000 skeleton (BONE payload
byte-identical, check_pack_skeleton) with no clip; the runtime loads the packs of the equipped pieces and
draws them with the player's skin, pose and transform. The naked body meshes such a piece replaces or
hides stay in c0000 and follow it through the piece table (player_body.header).

Display bits of a pack: ARMOR_BIT for a mesh that is always drawn, flag_bit(NN) for a mesh of source
material `#NN#...`, which another worn piece may hide with its invisibleFlagNN (a collar under a helm).

A piece whose source part draws nothing raises: an empty pack would hide the body and show no armor.
"""
from __future__ import annotations

from pathlib import Path

from . import formats as F
from .weapon_packs import check_pack_skeleton

ARMOR_BIT = 0


def flag_bit(flag: int) -> int:
    """The display bit of invisibleFlag `flag` (0..47); bit 31 is the mask's enable bit."""
    if not 0 <= flag < 48:
        raise ValueError(f"material flag {flag} is no invisibleFlag")
    return flag + 1 if flag < 30 else flag + 2


def armor_pack_name(armor_id: int) -> str:
    return f"ar_{int(armor_id)}"


def convert_armor_pack(game_root: Path, tables, armor_id: int, out_dir: Path, tex_conv, profile, *,
                       base_dsa: Path) -> Path:
    """Write out_dir/ar_<armor_id>.dsa (and its textures); return its path."""
    from soulstruct.flver import FLVER
    from . import character as CH
    from .player_body import mesh_flag
    from .player import PLAYER_MIN_TEXTURE_PX, PLAYER_PACK_ARMOR, armor_parts, load_player_binders
    if armor_id not in PLAYER_PACK_ARMOR:
        raise ValueError(f"armor {armor_id}: not a pack armor piece")
    names, _, report = armor_parts(tables["EquipParamProtector"].rows, [armor_id], game_root / "parts")
    binders = load_player_binders(game_root / "chr", game_root / "parts", names)
    binders.parts = [part for part in binders.parts if part[0] in names]   # no body, face or hair meshes
    if [part[0] for part in binders.parts] != names:
        raise ValueError(f"armor {armor_id}: part not loaded {names}")
    binders.game_root = game_root
    binders.geometry_optional = True
    binders.part_display_bits = {names[0]: ARMOR_BIT}
    flags = {i: mesh_flag(mesh.material.name) for i, mesh in enumerate(FLVER.from_bytes(binders.parts[0][1]).meshes)}
    binders.mesh_display_bits = {f"{names[0]}:{i}": flag_bit(flag) for i, flag in flags.items() if flag >= 0}
    binders.animation_sources, binders.event_sources = {}, {}
    model = armor_pack_name(armor_id)
    path = out_dir / f"{model}.dsa"
    result = CH.convert_character(None, model, [], out_dir, tex_conv, profile, (), binders=binders,
                                  hidden_parts=set(), min_texture_px=PLAYER_MIN_TEXTURE_PX, detail="own")
    data = path.read_bytes()
    try:
        c = F.read_character(data)
        if c.section("ANIM", F.CHAR_ANIM, required=False):
            raise ValueError(f"{model}: an armor pack holds no clip")
        check_pack_skeleton(data, Path(base_dsa).read_bytes())
        selectors = {m[7] for m in c.section("MATL", F.MATERIAL)}
        if not selectors or not selectors <= {ARMOR_BIT + 1} | {bit + 1 for bit in binders.mesh_display_bits.values()}:
            raise ValueError(f"{model}: {report[0]['part']} has no drawable mesh (display selectors "
                             f"{sorted(selectors)}, skipped {result.stats['skipped_meshes']})")
    except ValueError:
        path.unlink()
        raise
    return path


def convert_armor_packs(game_root: Path, tables, out_dir: Path, tex_conv, profile, *, base_dsa: Path) -> list[Path]:
    """Every player.PLAYER_PACK_ARMOR pack into out_dir (a chars/c0000 folder); paths in list order."""
    from .player import PLAYER_PACK_ARMOR
    return [convert_armor_pack(game_root, tables, armor, out_dir, tex_conv, profile, base_dsa=base_dsa)
            for armor in PLAYER_PACK_ARMOR]
