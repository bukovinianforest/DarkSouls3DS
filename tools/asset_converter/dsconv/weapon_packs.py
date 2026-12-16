"""Weapon class packs: chars/c0000/wp_a<group>.dsa, one per player motion group (stage 1).

A pack is a DSA1 character file on the player skeleton holding one class's clips and the models of
the class's weapons that are not already baked into c0000.dsa (player.PLAYER_EQUIPMENT), with their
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
"""
from __future__ import annotations

import re
from pathlib import Path

from . import formats as F
from .gameplay.weapon_class_source import (CLASS_GROUPS, DEMAKE_MOTION_DIVERGENCES, PACK_CLIPS, WEAPONS,
                                           class_weapons, resolve_import, source_clip)

BASE_GROUP_LIMIT = 20   # clips of groups a00..a19 (common motions) stay in c0000
SHIELD_GROUP = 48       # shields are held on L_Weapon; their pack holds meshes only
REPO_ROOT = Path(__file__).resolve().parents[3]
# Generated C++ tables whose clip ids a pack must serve: (header, array, weapon field, clip field).
GENERATED_TABLES = (
    ("src/gameplay/combat/equipment_source_tables.h", "kPlayerMotions", 10, 0),
    ("src/gameplay/combat/critical_source_tables.h", "kMotions", 0, 1),
    ("src/gameplay/combat/critical_source_tables.h", "kRiposteMotions", 0, 1),
    ("src/gameplay/combat/context_source_tables.h", "kParryShields", 0, 3),
)


def _baked_weapons() -> frozenset[int]:
    from .player import PLAYER_EQUIPMENT
    return frozenset(wid for wid, _, _ in PLAYER_EQUIPMENT)


def pack_part_bits(group: int) -> dict[int, int]:
    """Weapon id -> material display bit inside the pack, for the class's weapons that get a mesh
    (not baked into c0000), ascending weapon id from bit 0. Bit 31 is skipped (the legacy mask
    enable bit); the values stay below 64."""
    weapons = sorted(w for w in class_weapons(group) if w not in _baked_weapons())
    bits = [b for b in range(64) if b != 31]
    if len(weapons) > len(bits):
        raise ValueError(f"a{group}: {len(weapons)} pack weapons exceed the display mask")
    return dict(zip(weapons, bits))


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
    return clips


def pack_clip_ids(group: int) -> list[int]:
    """Sorted clip ids of the a<group> pack: for every class weapon and every PACK_CLIPS logical id its
    source clip and, when different, the clip it resolves to through full imports; the
    DEMAKE_MOTION_DIVERGENCES clips of these weapons; every clip the generated tables name for them.
    Clips of the common groups a00..a1x are left to c0000. The shield pack (SHIELD_GROUP) is mesh only:
    every shield clip the runtime plays (guard, parry, the a91 Buckler parry) stays in c0000."""
    if group == SHIELD_GROUP:
        return []
    weapons = class_weapons(group)
    ids = set()
    for weapon in weapons:
        for logical in PACK_CLIPS:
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
                full[group], hkx[group] = CH.tae_full_imports_ds1(taes[group]), CH.tae_hkx_imports_ds1(taes[group])
            target = full[group].get(current % 10000)
            if target is not None:
                current = events[ident] = target
                continue
            animation[ident] = hkx[group].get(current % 10000, current)
            break
    return animation, events


# Player anibnds only the packs read (player.PLAYER_ANIBNDS feeds c0000 and stays as it is): c0000_a8x
# holds the a80 HKX the Black Knight Sword's heavies play (a80_3300, a80_4300; c0000.anibnd has a80.tae).
PACK_ANIBNDS = ("c0000_a8x.anibnd.dcx",)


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
    if group not in CLASS_GROUPS:
        raise ValueError(f"a{group}: not a stage-1 weapon class")
    clips = pack_clip_ids(group)
    bits = pack_part_bits(group)
    rows = tables["EquipParamWeapon"].rows
    hands = [(w, "L_Weapon" if WEAPONS[w].motion == SHIELD_GROUP else "R_Weapon") for w in bits]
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
    binders.animation_sources, binders.event_sources = clip_sources(binders.anibnd.entries, clips)
    model = f"wp_a{group:02d}"
    path = out_dir / f"{model}.dsa"
    result = CH.convert_character(None, model, [], out_dir, tex_conv, profile, tuple(clips), binders=binders,
                                  hidden_parts=set(), min_texture_px=PLAYER_MIN_TEXTURE_PX)
    data = path.read_bytes()
    try:
        written = [a[0] for a in F.read_character(data).section("ANIM", F.CHAR_ANIM)]
        if written != clips:
            raise ValueError(f"{model}: clips missing from the source anibnds: {sorted(set(clips) - set(written))}")
        check_pack_skeleton(data, Path(base_dsa).read_bytes())
        selectors = {m[7] for m in F.read_character(data).section("MATL", F.MATERIAL)}
        if selectors != {bit + 1 for bit in bits.values()}:
            raise ValueError(f"{model}: a pack weapon has no drawable mesh "
                             f"(skipped {result.stats['skipped_meshes']})")
    except ValueError:
        path.unlink()
        raise
    return path


def convert_enabled_packs(game_root: Path, tables, out_dir: Path, tex_conv, profile, *, base_dsa: Path) -> list[Path]:
    """Write the pack of every enabled class (weapon_class_source.ENABLED_GROUPS) into out_dir, the
    chars/c0000 folder of base_dsa's player; return their paths in group order."""
    from .gameplay.weapon_class_source import ENABLED_GROUPS
    return [convert_weapon_pack(game_root, tables, group, out_dir, tex_conv, profile, base_dsa=base_dsa)
            for group in ENABLED_GROUPS]


def strip_pack_clips(data: bytes) -> bytes:
    """c0000.dsa without the clips of the enabled class packs (player.is_pack_clip); every other clip and
    section byte-identical (animation_patch.remove_animations)."""
    from .animation_patch import remove_animations
    from .player import is_pack_clip
    ids = [a[0] for a in F.read_character(data).section("ANIM", F.CHAR_ANIM) if is_pack_clip(a[0])]
    return remove_animations(data, ids) if ids else data
