"""Weapon packs: chars/c0000/wp_a<pack>.dsa, one per player motion group and one per weapon family with
a special attack category (weapon_class_source.pack_id).

A pack is a DSA1 character file on the player skeleton holding its weapons' clips and the models of
those weapons that are not already baked into c0000.dsa (player.PLAYER_EQUIPMENT), with their
blade hit volumes (HITV `WP_A_<equipModelId>` on R_Weapon, shields on L_Weapon). The runtime presents
c0000 plus the resident packs as one character, so a pack must share the base skeleton:
`check_pack_skeleton` requires the BONE payload byte-identical to the base file and INFO's
skeleton fields (bone_count, track_count) equal. INFO's other fields describe the pack's own meshes
(model name `wp_aNN`, bind-pose bounds, vertex dequantisation scale/offset, radius, vertex_bytes)
and differ from c0000 by design; the reserved words are written as zeros by convert_character.

Clip ids keep the original numbering (group*10000 + id). A clip that fully imports another one
(weapon_class_source.FULL_IMPORTS) is stored under its own id with the imported motion and events,
exactly as c0000 does today; the resolved id is stored as well unless it belongs to the common groups
a00..a1x, which stay in c0000 (a23_5100 fully imports a00_0110). See `pack_clip_ids`.

Material display bits inside a pack (`pack_part_bits`) are per pack, not c0000's bits; the format
version follows convert_character's rule (CHAR_WEARABLE_VERSION only for bits >= 32).

The catalyst pack wp_a41 (CATALYST_GROUP, the wepmotionCategory of every catalyst) is not a weapon
class: it holds the catalysts' meshes on R_Weapon (the runtime moves one to the left hand like any
left-held weapon) and the failed-cast clips. The cast clips are clip-only packs, one per cast motion
(player_magic.cast_packs, wp_a200 and up); the runtime holds the selected spell's while a catalyst is
equipped. Those are a00 clips, but c0000 never held them. The four rolls of the Dark Wood Grain Ring are one more
clip-only pack (ROLL_PACK), resident while the ring is worn; seldom actions another (SPARE_PACK).
"""
from __future__ import annotations

import json
import re
from pathlib import Path

from . import formats as F
from .gameplay.weapon_class_source import (DEMAKE_MOTION_DIVERGENCES, SHIELD_GROUPS, SHIELD_PACK_CLIPS, WEAPONS,
                                           pack_weapons as class_pack_weapons, packs, resolve_import, rig_model,
                                           source_clip, weapon_pack_clips)

BASE_GROUP_LIMIT = 20   # clips of groups a00..a19 (common motions) stay in c0000
SHIELD_GROUP = 48       # the shield pack holds meshes only; both SHIELD_GROUPS are held on L_Weapon
ROLL_PACK = 240         # equipment_loadout.NIMBLE_ROLLS, clips only
# Clips of seldom actions: leaving for another bonfire (src/gameplay/progression/warp_source_tables.h) and Repair Powder
# (goodsUseAnim 5, src/gameplay/progression/durability.h).
SPARE_PACK, WARP_CLIP, POWDER_CLIP = 241, 7725, 7560
# The Prism Stone (goodsUseAnim 7) and the Binoculars held and lowered (4; they go up by the powder's clip), each while its
# item lies in a quick slot (src/gameplay/character/guide_items.h).
GUIDE_PACKS = {250: (7580,), 251: (7561, 7562)}
# What a blow does to the player (src/gameplay/character/hit_reactions.h): one pack of the reactions and the weapon's
# bounces, and one pack of one clip per way to die, loaded at the death. 2000 is in c0000.dsa. A blow from the side that
# throws the player plays the clip of a blow from the front, turned a quarter (the game's own side clips move the same way).
REACTION_PACK = 242
# Falling off an edge and the landings by height (src/gameplay/character/fall_landing.h): in the same pack, at hand always.
FALL_CLIPS = (1500, 1550, 1750, 1755, 1760)
REACTION_CLIPS = (*FALL_CLIPS, *range(2001, 2008), *range(2010, 2014), 2016, 2017, *range(2020, 2023), 2026, 2027, 2040,
                  2045, 2052, 2053, 2087, 2088, 160, 162, 164, 233200, 234200, 235200, 253200, 254200, 255200, 363200, 364200, 365200)
DEATH_PACK = 140        # DEATH_PACK + the place in DEATH_CLIPS
DEATH_CLIPS = (6000, 6001, 6010, 6011, 6020, 6021, 6030, 6031, 6040, 6041, 6052, 6053, 6055, 6060, 6083)
# The guard with both hands on the weapon, one pack per stance (EquipParamWeapon.wepmotionBothHandId): raise, hold, the
# three blocks and the broken guard. The game asks for guard category 0 there (native 0x324070), ESD chr/c0000 1:0 plays
# the clips in the family of the stance. src/gameplay/combat/equipment_combat.h names the packs.
TWO_HAND_GUARD_PACK = 233       # + the stance
TWO_HAND_GUARD_STANCES, TWO_HAND_GUARD_CLIPS = (10, 12, 13), (1, 100, 140, 141, 142, 160)
REACTION_KEYS_PER_SECOND, REACTION_STILL_METRES = 15.0, 0.012
CATALYST_GROUP = 41     # catalysts (EquipParamWeapon.wepmotionCategory 41): meshes and the cast clips
# Catalysts whose source part has no mesh: the Pyromancy Flame's WP_A_0911.flver is empty (the flame is an
# effect). They get no display bit; convert_weapon_pack proves the source still has no mesh.
MESHLESS_CATALYSTS = {weapon: "WP_A_0911" for weapon in (*range(1330000, 1331501, 100), *range(1332000, 1332501, 100))}
REPO_ROOT = Path(__file__).resolve().parents[3]
# Generated C++ tables whose clip ids a pack must serve: (header, array, weapon field, clip field). The
# motion rows (kPlayerMotions) are shared between weapons; EQUIPMENT_DATA names each weapon's set.
GENERATED_TABLES = (
    ("src/gameplay/combat/critical_source_tables.h", "kMotions", 0, 1),
    ("src/gameplay/combat/critical_source_tables.h", "kRiposteMotions", 0, 1),
    ("src/gameplay/combat/context_source_tables.h", "kParryShields", 0, 3),
)
EQUIPMENT_DATA = "data/gameplay/asylum/melee_equipment.json"


def _baked_weapons() -> frozenset[int]:
    from .player import PLAYER_EQUIPMENT
    return frozenset(wid for wid, _, _ in PLAYER_EQUIPMENT)


def pack_weapons(group: int) -> tuple[int, ...]:
    """The weapons whose meshes a pack may hold: the pack's weapons, or the catalysts for wp_a41."""
    if group == CATALYST_GROUP:
        from .gameplay.player_magic import CATALYSTS
        return tuple(w for w in CATALYSTS if w not in MESHLESS_CATALYSTS)
    return class_pack_weapons(group)


def pack_part_bits(group: int) -> dict[int, int]:
    """Weapon id -> material display bit inside the pack, for the class's weapons that get a mesh
    (not baked into c0000, no animated model of its own), ascending weapon id from bit 0; weapons with one model (EquipParamWeapon
    equipModelId, such as 1411000-1414000) share its bit. Bit 31 is skipped (the legacy mask enable bit);
    the values stay below 64."""
    from .gameplay.weapon_class_source import WEAPONS
    weapons = sorted(w for w in pack_weapons(group) if w not in _baked_weapons() and not rig_model(w))
    model = {w: WEAPONS[w].model if w in WEAPONS else -w for w in weapons}
    models = list(dict.fromkeys(model[w] for w in weapons))
    bits = [b for b in range(64) if b != 31]
    if len(models) > len(bits):
        raise ValueError(f"a{group}: {len(models)} pack models exceed the display mask")
    bit = dict(zip(models, bits))
    return {w: bit[model[w]] for w in weapons}


def _table_rows(text: str, array: str) -> list[tuple]:
    """Rows of a generated `X array[] = { {..}, .. };` initialiser; integer fields as int, others None."""
    m = re.search(rf"\b{re.escape(array)}\s*\[\]\s*=\s*\{{(.*?)\n\s*\}};", text, re.S)
    if m is None:
        raise ValueError(f"generated table {array} not found")
    rows = []
    for body in re.findall(r"\{([^{}]*)\}", m.group(1)):
        fields = [f.strip() for f in body.split(",")]
        rows.append(tuple(int(f) if re.fullmatch(r"-?\d+", f) else None for f in fields))
    return rows


def generated_table_clips(weapons, root: Path = REPO_ROOT) -> set[int]:
    """Clip ids that the committed generated tables (motions, criticals, parry) name for `weapons`."""
    weapons = set(weapons)
    clips = set()
    texts = {}
    for header, array, weapon_field, clip_field in GENERATED_TABLES:
        if header not in texts:
            texts[header] = (root / header).read_text()
        clips |= {row[clip_field] for row in _table_rows(texts[header], array) if row[weapon_field] in weapons}
    data = json.loads((root / EQUIPMENT_DATA).read_text())
    sets = {row["motion_set"] for row in data["equipment"] if row["id"] in weapons}
    return clips | {row["clip"] for row in data["player_motions"] if row["weapon"] in sets}


def pack_clip_ids(group: int) -> list[int]:
    """Sorted clip ids of the a<group> pack: for every weapon of it and every logical id its motion group needs (weapon_pack_clips) its
    source clip and, when different, the clip it resolves to through full imports; the
    DEMAKE_MOTION_DIVERGENCES clips of these weapons; every clip the generated tables name for them.
    Clips of the common groups a00..a1x are left to c0000. The shield pack (SHIELD_GROUP) is mesh only:
    every shield clip the runtime plays (guard, parry, the a91 Buckler parry) stays in c0000; the
    greatshield pack adds their own guard clips (SHIELD_PACK_CLIPS)."""
    if group in SHIELD_PACK_CLIPS:
        return sorted(SHIELD_PACK_CLIPS[group])
    if group == CATALYST_GROUP:
        from .gameplay.player_magic import FAILED_CLIPS
        return sorted(FAILED_CLIPS)
    weapons = class_pack_weapons(group)
    ids = set()
    for weapon in weapons:
        for logical in weapon_pack_clips(WEAPONS[weapon].motion):
            clip = source_clip(weapon, logical)
            if clip is not None:
                ids |= {clip, resolve_import(clip)}
    ids |= {clip for (weapon, _), clip in DEMAKE_MOTION_DIVERGENCES.items() if weapon in weapons}
    ids |= generated_table_clips(weapons)
    return sorted(clip for clip in ids if clip // 10000 >= BASE_GROUP_LIMIT)


def clip_sources(entries, clips) -> tuple[dict[int, int], dict[int, int]]:
    """(animation_sources, event_sources) for convert_character, the rule convert_player applies:
    a type-1 (full) TAE import takes motion and events from the imported clip (followed to the end),
    a standard ImportsHKX takes only the motion."""
    from . import character as CH
    taes = {}
    for e in entries:
        m = re.fullmatch(r"a(\d+)\.tae", e.name.replace("\\", "/").rsplit("/", 1)[-1].lower())
        if m:
            taes[int(m.group(1))] = bytes(e.data)
    full, hkx = {}, {}
    animation, events = {}, {}
    for ident in clips:
        current, seen = ident, set()
        while True:
            if current in seen:
                raise ValueError(f"cyclic player TAE import at {ident}")
            seen.add(current)
            group = current // 10000
            if group not in taes:
                raise ValueError(f"clip {ident}: no a{group:02d}.tae in the player anibnds")
            if group not in full:
                full[group] = CH.tae_full_imports_ds1(taes[group])
                hkx[group] = CH.tae_hkx_imports_ds1(taes[group], skip_empty=True)
            target = full[group].get(current % 10000)
            if target is not None:
                current = events[ident] = target
                continue
            motion = hkx[group].get(current % 10000)
            if motion is None:
                animation[ident] = current
                break
            # a130_4800 takes the motion of a23_4800, which itself takes that of a23_3800.
            group, seen_motion = motion // 10000, {motion}
            while group in taes:
                further = CH.tae_hkx_imports_ds1(taes[group], skip_empty=True).get(motion % 10000)
                if further is None or further in seen_motion:
                    break
                motion, group = further, further // 10000
                seen_motion.add(motion)
            animation[ident] = motion
            break
    return animation, events


# Player anibnds only the packs read (player.PLAYER_ANIBNDS feeds c0000 and stays as it is): c0000_a8x
# holds the a80 HKX the Black Knight Sword's heavies play (a80_3300, a80_4300; c0000.anibnd has a80.tae),
# c0000_a6x and c0000_dlc those of the other special groups.
PACK_ANIBNDS = ("c0000_a8x.anibnd.dcx", "c0000_a6x.anibnd.dcx", "c0000_dlc.anibnd.dcx")
# Fists and claws have no blade between dummies 110 and 100: AtkParam_Pc hit0 of their lights is a sphere
# of radius 0.4 at dummy 120 (the Dragon Bone Fist's 3300 uses dummy 100; the same sphere stands for it).
FIST_GROUP, FIST_HIT = 42, (120, 0.4)


def check_pack_skeleton(pack: bytes, base: bytes) -> None:
    """The pack must animate the base skeleton: BONE bytes identical, INFO bone/track counts equal."""
    p, b = F.read_character(pack), F.read_character(base)
    pi, bi = p.section("INFO", F.CHAR_INFO)[0], b.section("INFO", F.CHAR_INFO)[0]
    if pi[1:3] != bi[1:3]:
        raise ValueError(f"pack INFO skeleton {pi[1:3]} != base {bi[1:3]} (bone_count, track_count)")
    if p.section("BONE") != b.section("BONE"):
        raise ValueError("pack BONE differs from the base skeleton")


def _stored_clips(data: bytes) -> dict[int, list[tuple]]:
    """Clip id -> the stored form of each of its records: (header without key/event offsets and name,
    key bytes, event bytes, root-motion sample bytes). INFO's track_count is part of the header."""
    c = F.read_character(data)
    tracks = c.section("INFO", F.CHAR_INFO)[0][2]
    keys = c.section("KEYS")[0]
    events = c.section("EVNT")[0]
    anims = c.section("ANIM", F.CHAR_ANIM)
    rmix = c.section("RMIX", F.CHAR_ROOT_MOTION, required=False)
    rmot = c.section("RMOT", required=False)
    samples = rmot[0] if rmot else b""
    out: dict[int, list[tuple]] = {}
    for i, (ident, frames, flags, fps, duration, trans_scale, key_offset, first_event, event_count, _name) in enumerate(anims):
        key_bytes = keys[key_offset:key_offset + frames * tracks * F.ANIM_KEY.size]
        event_bytes = events[first_event * F.TAE_EVENT.size:(first_event + event_count) * F.TAE_EVENT.size]
        first, count = rmix[i] if rmix else (0, 0)
        root = samples[first * F.ROOT_MOTION_SAMPLE.size:(first + count) * F.ROOT_MOTION_SAMPLE.size]
        header = F.CHAR_ANIM.pack(0, frames, flags, fps, duration, trans_scale, 0, 0, event_count, b"")
        out.setdefault(ident, []).append((tracks, header, key_bytes, event_bytes, root))
    return out


def shared_clip_conflicts(packs: dict[int, bytes]) -> tuple[int, list[str]]:
    """Clips stored more than once across the packs (group -> wp_aNN.dsa bytes): (how many clip ids
    are, errors). Every record of such a clip must store the same header (frame count, flags, fps,
    duration, translation scale, event count; track count), keys, events and root-motion samples,
    byte for byte: CompositeCharacter::build refuses a view whose parts differ on a shared clip
    (LoadError::Format, so neither pack becomes ready)."""
    seen: dict[int, list[tuple[int, tuple]]] = {}
    for group, data in sorted(packs.items()):
        for ident, records in _stored_clips(data).items():
            seen.setdefault(ident, []).extend((group, r) for r in records)
    errors: list[str] = []
    shared = 0
    parts = ("track count", "header", "keys", "events", "root motion")
    for ident, records in sorted(seen.items()):
        if len(records) < 2:
            continue
        shared += 1
        first_group, first = records[0]
        for group, record in records[1:]:
            differ = [name for name, a, b in zip(parts, first, record) if a != b]
            if differ:
                errors.append(f"clip {ident}: wp_a{group:02d}.dsa differs from wp_a{first_group:02d}.dsa "
                              f"({', '.join(differ)})")
    return shared, errors


def convert_weapon_pack(game_root: Path, tables, group: int, out_dir: Path, tex_conv, profile, *,
                        base_dsa: Path) -> Path:
    """Write out_dir/wp_a<group>.dsa (and its weapons' textures) for one class; return its path.
    Raises when a clip is missing from the source anibnds or the skeleton differs from `base_dsa`."""
    from . import character as CH
    from .player import PLAYER_MIN_TEXTURE_PX, held_part_rotations, load_player_binders, weapon_parts
    if not pack_weapons(group):
        raise ValueError(f"a{group}: not a weapon pack")
    clips = pack_clip_ids(group)
    bits = pack_part_bits(group)
    rows = tables["EquipParamWeapon"].rows
    if any(int(rows[w]["wepmotionCategory"]) != group for w in bits if group == CATALYST_GROUP):
        raise ValueError(f"a{group}: a catalyst no longer has wepmotionCategory {group}")
    hands = [(w, "L_Weapon" if group in SHIELD_GROUPS else "R_Weapon") for w in bits]
    if group == CATALYST_GROUP:
        from soulstruct.containers import Binder
        from soulstruct.flver import FLVER
        for weapon, part in MESHLESS_CATALYSTS.items():
            entries = Binder.from_path(game_root / "parts" / f"{part}.partsbnd.dcx").entries
            flver = FLVER.from_bytes(next(e for e in entries if e.name.lower().endswith(".flver")).data)
            if flver.meshes or f"WP_A_{int(rows[weapon]['equipModelId']):04d}" != part:
                raise ValueError(f"a{group}: catalyst {weapon} ({part}) is no longer mesh-less")
    hands = list({bits[w]: (w, bone) for w, bone in reversed(hands)}.values())[::-1]   # one part per model
    held, report = weapon_parts(rows, hands, game_root / "parts") if hands else ([], [])
    names = [name for name, _ in held]
    if len(set(names)) != len(names):
        raise ValueError(f"a{group}: two pack weapons share a model {names}")
    binders = load_player_binders(game_root / "chr", game_root / "parts", [], held)
    from soulstruct.containers import Binder
    known = {e.name.replace("\\", "/").rsplit("/", 1)[-1].lower() for e in binders.anibnd.entries}
    for name in PACK_ANIBNDS:
        if (game_root / "chr" / name).exists():
            binders.anibnd.entries += [e for e in Binder.from_path(game_root / "chr" / name).entries
                                       if e.name.replace("\\", "/").rsplit("/", 1)[-1].lower() not in known]
    binders.parts = [part for part in binders.parts if part[0] in names]   # no body, face or hair meshes
    if [part[0] for part in binders.parts] != names:
        raise ValueError(f"a{group}: weapon parts not loaded {names}")
    binders.game_root = game_root
    binders.geometry_optional = True
    binders.part_local_rotations = held_part_rotations(held, report, rows)
    binders.part_display_bits = {r["part"]: bits[r["weapon"]] for r in report}
    if group == FIST_GROUP:
        binders.part_hit_points = {name: FIST_HIT for name in names}
    binders.animation_sources, binders.event_sources = clip_sources(binders.anibnd.entries, clips)
    model = f"wp_a{group:02d}"
    path = out_dir / f"{model}.dsa"
    result = CH.convert_character(None, model, [], out_dir, tex_conv, profile, tuple(clips), binders=binders,
                                  hidden_parts=set(), min_texture_px=PLAYER_MIN_TEXTURE_PX, detail="own")
    data = path.read_bytes()
    try:
        written = [a[0] for a in F.read_character(data).section("ANIM", F.CHAR_ANIM)]
        if written != clips:
            raise ValueError(f"{model}: clips missing from the source anibnds: {sorted(set(clips) - set(written))}")
        check_pack_skeleton(data, Path(base_dsa).read_bytes())
        selectors = {m[7] for m in F.read_character(data).section("MATL", F.MATERIAL)}
        if selectors != {bit + 1 for bit in bits.values()}:
            raise ValueError(f"{model}: a pack weapon has no drawable mesh (display selectors "
                             f"{sorted(selectors)}, skipped {result.stats['skipped_meshes']})")
    except ValueError:
        path.unlink()
        raise
    return path


def convert_clip_pack(game_root: Path, group: int, clips: list[int], out_dir: Path, *, base_dsa: Path) -> list[int]:
    """Write out_dir/wp_a<group>.dsa with `clips` and no meshes; return the clips the source anibnds lack. The file is
    left out when none is found."""
    from . import character as CH
    from .player import load_player_binders
    from .profiles import get_profile
    from types import SimpleNamespace
    no_textures = SimpleNamespace(convert_all=lambda jobs, _: [])      # no meshes, no texture jobs
    binders = load_player_binders(game_root / "chr", game_root / "parts", [])
    have = {CH._anim_id(e.name) for e in binders.anibnd.entries if e.name.lower().endswith(".hkx")}
    binders.parts = []
    binders.game_root = game_root
    binders.geometry_optional = True
    binders.animation_sources, binders.event_sources = clip_sources(binders.anibnd.entries, clips)
    found = [c for c in clips if binders.animation_sources.get(c, c) in have]
    if found:
        path = out_dir / f"wp_a{group:02d}.dsa"
        CH.convert_character(None, path.stem, [], out_dir, no_textures, get_profile("low"), tuple(found), binders=binders,
                             hidden_parts=set())
        try:
            check_pack_skeleton(path.read_bytes(), Path(base_dsa).read_bytes())
        except ValueError:
            path.unlink()
            raise
    return [c for c in clips if c not in found]


def convert_enabled_packs(game_root: Path, tables, out_dir: Path, tex_conv, profile, *, base_dsa: Path) -> list[Path]:
    """Write every weapon pack (weapon_class_source.packs) into out_dir, the chars/c0000 folder of
    base_dsa's player; return their paths in pack order."""
    return [convert_weapon_pack(game_root, tables, pack, out_dir, tex_conv, profile, base_dsa=base_dsa)
            for pack in packs()]


def convert_player_packs(game_root: Path, tables, out_dir: Path, tex_conv, profile, *, base_dsa: Path) -> list[Path]:
    """convert_enabled_packs, then the catalyst pack wp_a41 (CATALYST_GROUP), the cast clip packs, the roll pack and
    the pack of seldom clips."""
    return (convert_enabled_packs(game_root, tables, out_dir, tex_conv, profile, base_dsa=base_dsa)
            + [convert_weapon_pack(game_root, tables, CATALYST_GROUP, out_dir, tex_conv, profile, base_dsa=base_dsa)]
            + convert_cast_packs(game_root, out_dir, base_dsa=base_dsa) + convert_roll_pack(game_root, out_dir, base_dsa=base_dsa)
            + convert_spare_pack(game_root, out_dir, base_dsa=base_dsa)
            + convert_guard_packs(game_root, out_dir, base_dsa=base_dsa) + convert_reaction_packs(game_root, out_dir, base_dsa=base_dsa))


def convert_cast_packs(game_root: Path, out_dir: Path, *, base_dsa: Path) -> list[Path]:
    """Write the clip packs of the spell casts (player_magic.cast_packs); return their paths in id order."""
    from .gameplay.player_magic import cast_packs
    paths = []
    for group, clips in cast_packs().items():
        missing = convert_clip_pack(game_root, group, clips, out_dir, base_dsa=base_dsa)
        if missing:
            raise ValueError(f"wp_a{group}: cast clips missing from the source anibnds: {missing}")
        paths.append(out_dir / f"wp_a{group:02d}.dsa")
    return paths


def convert_roll_pack(game_root: Path, out_dir: Path, *, base_dsa: Path) -> list[Path]:
    """The rolls of the Dark Wood Grain Ring (equipment_loadout.NIMBLE_ROLLS): the runtime loads them while it is worn."""
    from .gameplay.equipment_loadout import NIMBLE_ROLLS
    missing = convert_clip_pack(game_root, ROLL_PACK, list(NIMBLE_ROLLS), out_dir, base_dsa=base_dsa)
    if missing:
        raise ValueError(f"wp_a{ROLL_PACK}: rolls missing from the source anibnds: {missing}")
    return [out_dir / f"wp_a{ROLL_PACK}.dsa"]


def convert_spare_pack(game_root: Path, out_dir: Path, *, base_dsa: Path) -> list[Path]:
    """The clips of seldom actions: the runtime loads them while a bonfire's list of places is open or Repair Powder
    lies in a quick slot; and GUIDE_PACKS."""
    missing = convert_clip_pack(game_root, SPARE_PACK, [WARP_CLIP, POWDER_CLIP], out_dir, base_dsa=base_dsa)
    if missing:
        raise ValueError(f"wp_a{SPARE_PACK}: clips missing from the source anibnds: {missing}")
    for group, clips in GUIDE_PACKS.items():
        if convert_clip_pack(game_root, group, list(clips), out_dir, base_dsa=base_dsa):
            raise ValueError(f"wp_a{group}: clips missing from the source anibnds")
    return [out_dir / f"wp_a{group}.dsa" for group in (SPARE_PACK, *GUIDE_PACKS)]


def convert_guard_packs(game_root: Path, out_dir: Path, *, base_dsa: Path) -> list[Path]:
    """The guards with both hands on the weapon (TWO_HAND_GUARD_STANCES): the runtime loads the held weapon's. Fewer
    keys, as in the reactions."""
    from .animation_patch import thin_animations
    paths = []
    for stance in TWO_HAND_GUARD_STANCES:
        group = TWO_HAND_GUARD_PACK + stance
        clips = [stance * 10000 + clip for clip in TWO_HAND_GUARD_CLIPS]
        missing = convert_clip_pack(game_root, group, clips, out_dir, base_dsa=base_dsa)
        if missing:
            raise ValueError(f"wp_a{group}: guard clips missing from the source anibnds: {missing}")
        path = out_dir / f"wp_a{group}.dsa"
        path.write_bytes(thin_animations(path.read_bytes(), REACTION_KEYS_PER_SECOND, REACTION_STILL_METRES))
        paths.append(path)
    return paths


def convert_reaction_packs(game_root: Path, out_dir: Path, *, base_dsa: Path) -> list[Path]:
    """The reactions to blows and the deaths, with fewer keys (animation_patch.thin_animations)."""
    from .animation_patch import thin_animations
    paths = []
    for group, clips in ((REACTION_PACK, REACTION_CLIPS), *((DEATH_PACK + i, (c,)) for i, c in enumerate(DEATH_CLIPS))):
        missing = convert_clip_pack(game_root, group, list(clips), out_dir, base_dsa=base_dsa)
        if missing:
            raise ValueError(f"wp_a{group}: reactions missing from the source anibnds: {missing}")
        path = out_dir / f"wp_a{group}.dsa"
        path.write_bytes(thin_animations(path.read_bytes(), REACTION_KEYS_PER_SECOND, REACTION_STILL_METRES))
        paths.append(path)
    return paths


def strip_pack_clips(data: bytes) -> bytes:
    """c0000.dsa without the clips of the enabled class packs (player.is_pack_clip); every other clip and
    section byte-identical (animation_patch.remove_animations)."""
    from .animation_patch import remove_animations
    from .player import is_pack_clip
    ids = [a[0] for a in F.read_character(data).section("ANIM", F.CHAR_ANIM) if is_pack_clip(a[0])]
    return remove_animations(data, ids) if ids else data
