"""Player model: the c0000 skeleton (chr/c0000.chrbnd has bones, no meshes) dressed in armor parts
(parts/<HD|BD|AM|LG>_<A|M>_<equipModelId>.partsbnd), baked into one skinned model chars/c0000/c0000.dsa
so the runtime draws it like any character. The equipment comes from a starting class (CharaInitParam
row: 'knight' = 3001, Broadsword, Tower Kite Shield, Knight set) or from EquipParamProtector ids. The
armor rows give each piece's part model, category and the '#NN#' sub-meshes it hides
(invisibleFlagNN); the weapon rows give the weapon model (parts/WP_A_<equipModelId>.partsbnd), whose
rigid meshes are baked onto the hand's weapon bone (right hand R_Weapon, left hand L_Weapon), which the
clips animate.

Under the armor the male base parts are FC_M_0000 (back of the head), FG_A_0000 (the FaceGen face,
sub-meshes #12# / #13#) and HR_M_0000 (hair), together with their source _M Hollow variants. A helm's
invisible flags drop what it covers; runtime display bits select one form. Human textures are shared:
parts/Common_Body.tpf and facegen/FaceGen.fgbnd:facegen.tpf. The Hollow diffuse is generated from the
same binder's original face_m.bmp, with the source _M eye texture.

The player's clips are split over several anibnds: c0000.anibnd holds the skeleton and the TAE files,
c0000_a00_lo / _md / _hi the base clips (idle, walk, run, rolls, deaths) used here.
"""
from __future__ import annotations

import re
from pathlib import Path
from types import SimpleNamespace

CROSSBOW_MUZZLES = (45, 46, 55, 56)  # TAE2 of a46/a84/a85/a129: R_Weapon 45 and 55, L_Weapon 46 and 56
CLASS_PRESETS = {"knight": 3001, "warrior": 3000, "wanderer": 3002, "thief": 3003}
DEFAULT_PLAYER = ("class", 3001)  # the default playable character is the DSR Knight
ARMOR_SLOTS = ("equip_Helm", "equip_Armer", "equip_Gaunt", "equip_Leg")
WEAPON_SLOTS = (("equip_Wep_Right", "R_Weapon"), ("equip_Wep_Left", "L_Weapon"))
# Original first-visit ItemLotParam weapon rewards, packed into the existing player's
# display-mask attachments. Bits 24/25 remain compatible with the accepted Knight asset.
PLAYER_EQUIPMENT = ((202000, "R_Weapon", 24), (1452000, "L_Weapon", 25),
                    (203000, "R_Weapon", 26), (201000, "R_Weapon", 27),
                    (1454000, "L_Weapon", 28), (1200000, "R_Weapon", 29),
                    (1456000, "L_Weapon", 22),  # Oscar's source ItemLot7020, unreinforced Crest Shield
                    (206000, "R_Weapon", 16), (1472000, "L_Weapon", 17),
                    (1401000, "L_Weapon", 18), (200000, "R_Weapon", 19),
                    (1406000, "L_Weapon", 20), (1410000, "L_Weapon", 21), (1450000, "L_Weapon", 36),
                    (400000, "R_Weapon", 39), (1408000, "L_Weapon", 40),
                    (103000, "R_Weapon", 41), (1404000, "L_Weapon", 42),
                    (211000, "R_Weapon", 53))  # Drake Sword; class/body parts occupy bits 43..52
PLAYER_ARMOR = ((390000,0),(391000,1),(392000,2),(393000,3),
                (210000,32),(211000,33),(212000,34),(213000,35),
                (360000,43),(361000,44),(362000,45),(363000,46),
                (300000,47),(301000,48),(302000,49),(303000,50))
# Armor pieces kept out of c0000 (its 64-bit display mask is full): each is a mesh-only pack
# chars/c0000/ar_<id>.dsa (armor_packs.py) drawn with the player's skin while equipped. The body groups
# still answer to them through the piece table (player_body.header). The caster
# classes' starting armor (CharaInitParam 3006-3008; the Cleric's helm 900000 is the source's bare-head
# placeholder, worn as an empty slot like the Deprived's 900000-903000).
_FIRST_PACK_ARMOR = (220000, 221000, 222000, 223000,   # Sorcerer
                     230000, 231000, 232000, 233000,   # Pyromancer
                     311000, 312000, 313000)           # Cleric (no helm)
# Every other EquipParamProtector set (id / 10000) the game hands out: helm 0, chest 1, hands 2, legs 3.
# No lot, shop, starting class or event gives the sets 37 and 65.
# equipment_loadout.check_armor compares the list with the PARAM rows.
UNOBTAINABLE_ARMOR_SETS = (37, 65)
_PARTIAL_ARMOR_SETS = {19: (0,), 48: (0, 1, 3), 50: (0, 1, 3), 52: (0, 1, 3), 56: (0,), 57: (0,), 58: (0,), 59: (0,),
                       60: (0,), 61: (0,), 62: (0,), 63: (0,), 71: (0,), 72: (0,)}
ARMOR_SETS = tuple(n for n in range(1, 73) if n not in (3, 26, 43) + UNOBTAINABLE_ARMOR_SETS)
PLAYER_PACK_ARMOR = _FIRST_PACK_ARMOR + tuple(
    family * 10000 + piece * 1000 for family in ARMOR_SETS for piece in _PARTIAL_ARMOR_SETS.get(family, (0, 1, 2, 3))
    if family * 10000 + piece * 1000 not in _FIRST_PACK_ARMOR + tuple(ident for ident, _ in PLAYER_ARMOR))
CATEGORY_PREFIX = {5: "HD", 2: "BD", 1: "AM", 6: "LG"}          # EquipParamProtector.equipModelCategory
# idle, walks, run, rolls (forward / back / sides), stagger, jump (take-off, air, landing), door pushes
# (ObjActParam playerAnimId: 7110 cell door, 7120 double door); 7410 is the source
# EMEVD player animation for the CP1 light wall and boss fog; one-handed straight sword attacks
# (group a23, c0000_a2x): light combo 233000 / 233001 / 233002, heavy 233300 / 233301; ladders (root
# motion): 7010 on from below (+0.47 m), 7011 / 7012 a rung up (+0.5 m, either hand), 7013 / 7014 off
# at the top (+1.54 m up, 0.94 m ahead), 7020 on from the top (turns 180 degrees, 0.95 m ahead, 1.54 m
# down), 7021 / 7022 a rung down, 7023 / 7024 off at the bottom (-0.46 m). Combat, chosen by the bones'
# paths over each clip (L_Weapon is the shield; the HKX bones face -z, the converted model +z): 1 holds
# the shield before the chest (the guard, a 1.33 s loop), 100 brings it there (0.53 s, ends in 1's
# pose), 110 a broken guard (the shield knocked aside, the head down to 1.25 m, back to the idle pose,
# 1.17 s), 6065 a death (the head ends 0.08 m above the floor, 1.33 s). Not 83: it swings the shield
# onto the back.
PLAYER_ANIMS = (0, 200, 201, 202, 203, 500, 700, 701, 702, 703, 900,  # 900: MoveParam.dashEscapeF, the running jump
                2000, 7060, 7061, 7062, 7110, 7120, 7410, 7500, 7530,
                710, 711, 712, 713, 720, 721, 722, 723, 730, 731, 732, 733,  # native MoveParam5/10/15
                233000, 233001, 233002, 233300, 233301, 533300, 233800, 233801, 233810,  # a53_3301 fully imports a53_3300
                584300,  # Drake Sword two-handed heavy (a58_4300, own TAE: bullet 1000 at dummy 1); 4301/4310 import it
                233100,234000,234001,234002,234300,234301,234310,234100,234500,234600,234900,
                234810,30,40,86,91,5,104,150,151,152,
                100000,100200,100201,100202,100203,100500,
                233400,  # ThrowParam backstab / source TAE304, a paired critical
                233201, 485100,  # source straight-sword riposte and shield parry
                680, 690, 695, 696, 697, 233500, 233600, 233900,
                7010, 7011, 7012, 7013, 7014, 7020, 7021, 7022, 7023, 7024,
                1, 100, 110, 140, 141, 142, 6065, 7585, 7586, 7587,  # ESD guard actions1/3/4
                7550,  # ESD item type3: Firebomb/Black Firebomb; TAE65 dummy17
                7540,  # ESD item type2: Alluring Skull; TAE65 dummy1
                7501,  # ESD item animation type 9: consume soul item; TAE65 at frame 57
                7805,  # MSB c0000_0002 default animation: Oscar's seated, near-death pose
                7697, 7699, 7700, 7701, 7702,  # common763 / eventCommon: reverse, Kindle, sit, leave
                445500, 445510, 444000, 444030, 7510)  # ESD bow draw/hold/fire/under-stat/empty
from .gameplay.player_locomotion import REQUIRED_CLIPS as PLAYER_LOCOMOTION_ANIMS
PLAYER_ANIMS = tuple(dict.fromkeys(PLAYER_ANIMS + PLAYER_LOCOMOTION_ANIMS))

# Source dagger20/special72, curved sword28 and Target Shield91 families.
PLAYER_CLASS_ANIMS = (
    203000,203001,203002,203100,203201,203400,203500,203600,203800,
    203801,203810,203900,204000,204001,204002,204100,204500,204600,
    204800,204801,204810,204900,283000,283001,283002,283100,283300,
    283301,283500,283600,283800,283801,283810,283900,284000,284001,
    284002,284100,284300,284301,284310,284500,284600,284800,284801,
    284810,284900,723300,723301,724300,724301,724310,915100)
PLAYER_ANIMS = tuple(dict.fromkeys(PLAYER_ANIMS + PLAYER_CLASS_ANIMS))

# Weapon-class packs (stage 1): every clip of an enabled class's pack groups (its motion group and the
# special groups of its weapons, weapon_class_source.pack_groups) leaves c0000.dsa for
# chars/c0000/wp_aNN.dsa (weapon_packs.convert_weapon_pack). c0000 keeps the common clips: groups
# a00..a1x, the bow (a44), shields (a47, a48) and the Target Shield parry (a91), which configurePlayerHands
# and the item, guard, ladder and event systems use. Class clips the runtime needs at startup (233100,
# 234000..234310) move as well; the runtime reads them from the resident pack.
from .gameplay.weapon_class_source import (ENABLED_GROUPS as _ENABLED_GROUPS, SHIELD_GROUPS as _SHIELD_GROUPS,
                                           pack_groups as _pack_groups, packs as _packs)


def pack_clip_groups(enabled) -> frozenset[int]:
    """Clip groups that leave c0000 for the packs of the `enabled` classes. The shield packs hold no
    a47/a48/a91 clip (weapon_packs.pack_clip_ids), so the shield groups always stay in c0000."""
    return frozenset(g for p in _packs(enabled) if p not in _SHIELD_GROUPS for g in _pack_groups(p))


PACK_GROUPS = pack_clip_groups(_ENABLED_GROUPS)


def is_pack_clip(clip: int) -> bool:
    """True for a clip that belongs to an enabled class pack, never to c0000."""
    return clip // 10000 in PACK_GROUPS


PLAYER_PACK_ANIMS = tuple(c for c in PLAYER_ANIMS if is_pack_clip(c))
PLAYER_COMMON_ANIMS = tuple(c for c in PLAYER_ANIMS if not is_pack_clip(c))
PLAYER_ANIMS = PLAYER_COMMON_ANIMS

# Audited but not part of this checkpoint's supported conversion contract:
# a23_4800/4801 have HKX-only imports of233800/233801 and their own TAE.
# The current player import adapter handles the reviewed stance chain only.
# Do not advertise these absent clips or replace them with one-hand events.
# Ordinary one-handed plunge remains supported; two-handed plunge requires
# the import adapter plus separate native acceptance before enabling these IDs.
# They are never in c0000; the a23 pack holds them (weapon_class_source.PACK_CLIPS).
PLAYER_DEFERRED_ANIMS = (234800, 234801)
PLAYER_ANIBNDS = ("c0000.anibnd.dcx", "c0000_a00_lo.anibnd.dcx", "c0000_a00_md.anibnd.dcx", "c0000_a00_hi.anibnd.dcx",
                  "c0000_a1x.anibnd.dcx", "c0000_a2x.anibnd.dcx", "c0000_a3x.anibnd.dcx", "c0000_a4x.anibnd.dcx", "c0000_a5x.anibnd.dcx", "c0000_a7x.anibnd.dcx", "c0000_a9x.anibnd.dcx")
MODEL = "c0000"
BASE_PARTS = ("FC_M_0000", "FG_A_0000", "HR_M_0000")
HOLLOW_BASE_PARTS = tuple(name + "_M" for name in BASE_PARTS)
HUMAN_DISPLAY_BIT, HOLLOW_DISPLAY_BIT = 30, 23  # equipment uses bits 24..29; bit 31 enables masks
PLAYER_MIN_TEXTURE_PX = 64   # the face texture would otherwise get 16 x 16 at the profile's density


def validate_display_allocation(choices, body_groups, armor_count):
    """DSA2 uint64 selection; legacy bit31 still enables it. Reject all collisions."""
    owners = [(bit, f'armor{ident}') for ident,bit in PLAYER_ARMOR[:armor_count]]
    owners += [(g['bit'], f'body{i}') for i, g in enumerate(body_groups)]
    owners += [(HUMAN_DISPLAY_BIT, 'human compatibility'), (HOLLOW_DISPLAY_BIT, 'hollow compatibility')]
    owners += [(bit, f'weapon{wid}') for wid, _, bit in choices]
    seen = {}
    for bit, owner in owners:
        if bit < 0 or bit >= 64 or bit == 31 or bit in seen:
            raise ValueError(f'display-mask collision/out-of-range: {owner} bit{bit}, existing={seen.get(bit)}')
        seen[bit] = owner
    if len({wid for wid, _, _ in choices}) != len(choices):
        raise ValueError('duplicate player equipment identity')


def parse_player(spec: str) -> tuple:
    """'knight' (a starting class) or 'class:<CharaInitParam row>' -> ('class', row); comma-separated
    EquipParamProtector ids -> ('armor', ids) (no weapons); '' -> ()."""
    spec = spec.strip().lower()
    if not spec:
        return ()
    if spec in CLASS_PRESETS:
        return ("class", CLASS_PRESETS[spec])
    if spec.startswith("class:"):
        return ("class", int(spec[6:]))
    return ("armor", tuple(int(x) for x in spec.split(",") if x.strip()))


def resolve_equipment(tables: dict, spec: tuple) -> tuple[tuple[int, ...], list[tuple[int, str]]]:
    """(armor ids, [(weapon id, weapon bone)]) for a parsed player spec."""
    if not spec:
        return (), []
    kind, value = spec
    if kind == "armor":
        return tuple(value), []
    row = tables["CharaInitParam"].rows.get(int(value)) if "CharaInitParam" in tables else None
    if row is None:
        raise ValueError(f"player class {value}: no CharaInitParam row")
    armor = tuple(int(row[k]) for k in ARMOR_SLOTS if int(row.get(k, -1)) > 0)
    weapons = [(int(row[k]), bone) for k, bone in WEAPON_SLOTS if int(row.get(k, -1)) > 0]
    return armor, weapons


def weapon_parts(rows: dict, weapons, parts_dir: Path) -> tuple[list[tuple[str, str]], list[dict]]:
    """[(WP_A_<model> binder, weapon bone)] and a report line per weapon. Reinforced ids (+N) fall back
    to the base weapon's row."""
    parts, report = [], []
    for wid, bone in weapons:
        row = rows.get(int(wid)) or rows.get(int(wid) - int(wid) % 100)
        if row is None:
            raise ValueError(f"weapon {wid}: no EquipParamWeapon row")
        name = f"WP_A_{int(row['equipModelId']):04d}"
        if not (parts_dir / f"{name}.partsbnd.dcx").exists():
            raise ValueError(f"weapon {wid}: no {name}.partsbnd.dcx")
        parts.append((name, bone))
        report.append({"weapon": int(wid), "part": name, "bone": bone})
    return parts, report


def armor_parts(rows: dict, armor_ids, parts_dir: Path) -> tuple[list[str], set[int], list[dict]]:
    """Part binder names (male where a piece has gendered models), the union of the pieces'
    invisible flags and a report line per piece."""
    names, hidden, report = [], set(), []
    for aid in armor_ids:
        row = rows.get(int(aid))
        if row is None:
            raise ValueError(f"armor {aid}: no EquipParamProtector row")
        prefix = CATEGORY_PREFIX.get(int(row["equipModelCategory"]))
        if prefix is None:
            raise ValueError(f"armor {aid}: equipModelCategory {row['equipModelCategory']} is not a body part")
        model_id = int(row["equipModelId"])
        name = next((f"{prefix}_{g}_{model_id:04d}" for g in ("A", "M")
                     if (parts_dir / f"{prefix}_{g}_{model_id:04d}.partsbnd.dcx").exists()), None)
        if name is None:
            raise ValueError(f"armor {aid}: no {prefix}_A/M_{model_id:04d}.partsbnd.dcx")
        flags = {k for k in range(48) if int(row.get(f"invisibleFlag{k:02d}", 0))}
        hidden |= flags
        names.append(name)
        report.append({"armor": int(aid), "slot": tuple(CATEGORY_PREFIX.values()).index(prefix) + 1, "part": name,
                       "hides": sorted(flags)})
    return names, hidden, report


def load_player_binders(chr_dir: Path, parts_dir: Path, part_names: list[str],
                        attachments=(), *, hollow_parts: bool = False, hair: int = 0) -> SimpleNamespace:
    """Binders for convert_character: the c0000 skeleton and clips, the body and armor parts (skinned by
    bone name) and `attachments` [(part, bone)] whose meshes all go on that bone (weapons)."""
    from soulstruct.containers import Binder, TPF
    chrbnd = Binder.from_path(chr_dir / f"{MODEL}.chrbnd.dcx")
    flver = next((e for e in chrbnd.entries if e.name.lower().endswith(".flver")), None)
    if flver is None:
        raise ValueError(f"{MODEL}: no FLVER in chrbnd")
    tpfs = [TPF.from_bytes(e.data) for e in chrbnd.entries if e.name.lower().endswith(".tpf")]
    entries = []
    for name in PLAYER_ANIBNDS:
        if (chr_dir / name).exists():
            entries += Binder.from_path(chr_dir / name).entries
    tpfs += shared_body_tpfs(chr_dir.parent)
    parts = []
    if hair not in (0, 1): raise ValueError("unverified player hair source")
    human_base = ("FC_M_0000", "FG_A_0000", f"HR_M_{hair:04d}")
    hollow_base = tuple(n+"_M" for n in human_base)
    base = human_base + (hollow_base if hollow_parts else ())
    for name, bone in [(n, None) for n in list(base) + list(part_names)] + list(attachments):
        if not (parts_dir / f"{name}.partsbnd.dcx").exists():
            if name in base:
                raise ValueError(f"player Hollow appearance: missing source part {name}")
            continue  # a base part another game version lacks: its meshes are simply not there
        b = Binder.from_path(parts_dir / f"{name}.partsbnd.dcx")
        flvers = [e for e in b.entries if e.name.lower().endswith(".flver")]
        # weapons carry a second FLVER (WP_A_0204_1.flver); the one named after the binder is the model
        fl = next((e for e in flvers if e.name.replace("\\", "/").split("/")[-1].lower() == f"{name.lower()}.flver"),
                  flvers[0] if flvers else None)
        if fl is None:
            raise ValueError(f"{name}: no FLVER in partsbnd")
        parts.append((name, bytes(fl.data), bone))
        tpfs += [TPF.from_bytes(e.data) for e in b.entries if e.name.lower().endswith(".tpf")]
    return SimpleNamespace(anibnd=SimpleNamespace(entries=entries), flver=bytes(flver.data), tpfs=tpfs, parts=parts)


def shared_body_tpfs(game_root: Path) -> list:
    """Skin and face textures the body parts reference but do not carry."""
    from soulstruct.containers import Binder, TPF
    from .textures import _read_tpf_bytes
    tpfs = []
    for name in ("Common_Body.tpf", "Common_Body_M.tpf"):
        if (game_root / "parts" / name).exists():
            tpfs.append(TPF.from_bytes(_read_tpf_bytes(game_root / "parts" / name)))
    if (game_root / "facegen" / "FaceGen.fgbnd").exists():
        fg = Binder.from_path(game_root / "facegen" / "FaceGen.fgbnd")
        tpfs += [TPF.from_bytes(e.data) for e in fg.entries if e.name.lower().endswith(".tpf")]
    return tpfs


def held_part_rotations(attachments, equipment, weapon_rows):
    """DS1 part-local frames, before the character's animated weapon bone.

    A right-hand part needs Rx(pi) * Ry(pi) = Rz(pi); the left shield
    needs Rx(pi). R_Weapon's HKX pose itself is already correct. This is
    also the DS1/DS1R branch of DSAnimStudio NewChrAsm.UpdateWeaponTransforms
    (f1bff06cd422de991b0a0fa8a2da81db43417318, lines 879-910).
    Use the physical attachment: the right-slot bow is held on L_Weapon.
    The character converter applies these frames to mesh AND blade volumes.
    """
    rows = {part["part"]: weapon_rows.get(part["weapon"]) or
            weapon_rows.get(part["weapon"] - part["weapon"] % 100) for part in equipment}
    rotations = {}
    for name, bone in attachments:
        if bone == "R_Weapon":
            rotations[name] = ((-1, 0, 0), (0, -1, 0), (0, 0, 1))
        elif bone == "L_Weapon" and rows[name] and int(rows[name].get("weaponCategory", -1)) == 12:
            rotations[name] = ((1, 0, 0), (0, -1, 0), (0, 0, -1))
    return rotations


def convert_player(game_root: Path, tables: dict, spec: tuple, out_dir: Path, tex_conv, profile,
                   anim_ids=PLAYER_ANIMS, *, hair: int = 0, preview_only: bool = False, face: int = 0):
    from . import character as CH
    armor_ids, weapons = resolve_equipment(tables, spec)
    choices = PLAYER_EQUIPMENT if spec == DEFAULT_PLAYER else ()
    if preview_only:
        if spec != DEFAULT_PLAYER: raise ValueError("preview class is not supported")
        choices = tuple(c for c in choices if c[0] in (202000,1452000,201000,1450000,400000,1408000,103000,1404000))
    if choices:
        weapons = [(wid, bone) for wid, bone, _ in choices]
    if spec == DEFAULT_PLAYER: armor_ids = [ident for ident, _ in PLAYER_ARMOR]
    names, hidden, report = armor_parts(tables["EquipParamProtector"].rows, armor_ids, game_root / "parts")
    held, held_report = weapon_parts(tables["EquipParamWeapon"].rows, weapons, game_root / "parts") if weapons else ([], [])
    # Logical right-hand equipment, physically held by the left hand while shooting:
    # a44 HKX places L_Weapon ahead of the body and R_Weapon at the drawn string.
    # The skeleton/model format and all existing sword/shield attachments stay unchanged.
    held = [(name, "L_Weapon" if name == "WP_A_1300" else bone) for name, bone in held]
    from .player_body import NAKED_PARTS, bindings as body_bindings
    variable_loadout = spec == DEFAULT_PLAYER
    naked = list(NAKED_PARTS) + ([] if preview_only else [n+'_M' for n in NAKED_PARTS]) if variable_loadout else []
    binders = load_player_binders(game_root / "chr", game_root / "parts", names+naked, held, hollow_parts=not preview_only, hair=hair)
    binders.game_root = game_root  # source MTDs for the same renderer/material path as other characters
    # The game generates this diffuse at runtime from FaceGen's Hollow bitmap. It is not in
    # facegen.tpf: the _M back-of-head FLVER references FG_m_face_org_M_d directly. Keep the
    # original pixels and use the existing texture conversion, rather than tinting a human face.
    import io
    import numpy as np
    from PIL import Image
    from soulstruct.containers import Binder
    facegen = Binder.from_path(game_root / "facegen" / "FaceGen.fgbnd")
    faces = [e for e in facegen.entries if e.name.replace('\\', '/').rsplit('/', 1)[-1].lower() == 'face_m.bmp']
    if len(faces) != 1:
        raise ValueError('player Hollow appearance: source face_m.bmp must be unique')
    with Image.open(io.BytesIO(faces[0].data)) as image:
        binders.texture_images = {'fg_m_face_org_m_d': np.array(image.convert('RGBA'))}
    binders.part_diffuse_overrides = {
        'FG_A_0000_M': {'fg_m_face_org_d': 'fg_m_face_org_m_d', 'fg_eye': 'fg_eye_m'},
    }
    if face:
        from .facegen import bind_preset
        face_report = bind_preset(binders, game_root, tables, face)
    # Keep both the visible part and its combat volume in the DS1 equipment
    # frame. Rotating only the rendered sword leaves contacts behind the hand.
    binders.part_local_rotations = held_part_rotations(held, held_report, tables["EquipParamWeapon"].rows)
    a00 = [e for e in binders.anibnd.entries if e.name.replace('\\', '/').rsplit('/',1)[-1].lower()=='a00.tae']
    if len(a00)!=1:
        raise ValueError('player a00 TAE must be unique')
    imports = CH.tae_hkx_imports_ds1(bytes(a00[0].data))
    if imports.get(7697)!=7699:
        raise ValueError('source Reverse Hollowing HKX-only import changed')
    binders.animation_sources = {7697:imports[7697]}
    binders.event_sources = {}
    tae_groups = {int(e.name.replace('\\','/').rsplit('/',1)[-1][1:3]):e for e in binders.anibnd.entries
                  if re.fullmatch(r'a\d\d\.tae',e.name.replace('\\','/').rsplit('/',1)[-1])}
    # Source hand-transition clips retain their logical identities. Full imports
    # import TAE AND HKX; the a00_0091 HKX-only import keeps a00_0091 events.
    for ident in tuple(dict.fromkeys((30,40,86,91,7005) + tuple(anim_ids))):
        current=ident;seen=set()
        while True:
            if current in seen:raise ValueError('player cyclic stance TAE import')
            seen.add(current);entry=tae_groups[current//10000]
            full=CH.tae_full_imports_ds1(entry.data).get(current%10000)
            hkx=CH.tae_hkx_imports_ds1(entry.data).get(current%10000)
            if full is not None:
                current=full;binders.event_sources[ident]=current;continue
            binders.animation_sources[ident]=hkx if hkx is not None else current
            break
    binders.extra_dummy_refs = (1,2,5,17,230,231,246,131,3,7,8,120,132) + CROSSBOW_MUZZLES  # 3/7/8/120/132: spell cast points
    # The bow FLVER is dynamic in its own four-bone frame. Those limb/string
    # animations are not in c0000: bake its source rest mesh rigidly into the
    # selected hand frame, rather than weighting weapon-local vertices as if
    # they were already in the character's bind space.
    binders.rigid_part_attachments = {"WP_A_1300"}
    # Existing Material.reserved display masks: offline attachment slots, not original NPC bits.
    display_bits = {wid: bit for wid, _, bit in choices}
    binders.part_display_bits = {r["part"]: display_bits.get(r["weapon"], 24 if r["bone"] == "R_Weapon" else 25)
                                 for r in held_report}
    if variable_loadout:
        for a, (_, bit) in zip(report, PLAYER_ARMOR): a["bit"] = bit
        _, _, pack_report = armor_parts(tables["EquipParamProtector"].rows, PLAYER_PACK_ARMOR, game_root / "parts")
        body_rows, body_groups = body_bindings(binders.parts, report + pack_report, game_root / "parts")
        validate_display_allocation(choices, body_groups, len(report))
        binders.mesh_display_bits = {f"{x['part']}:{x['mesh']}":x['bit'] for x in body_rows}
        binders.part_display_bits.update({a['part']:a['bit'] for a in report})
        import json
        out_dir.mkdir(parents=True, exist_ok=True)  # a fresh conversion has no chars/c0000 yet
        (out_dir/'c0000-visibility.json').write_text(json.dumps(dict(armor=report,pack_armor=pack_report,groups=body_groups,meshes=body_rows),indent=2)+'\n')
    else:
        # Keep the pre-existing fixed-outfit conversion contract for other
        # CLI class/armor previews. This checkpoint only admits Knight gear.
        binders.part_display_bits.update({name:HUMAN_DISPLAY_BIT for name in BASE_PARTS})
        binders.part_display_bits.update({name:HOLLOW_DISPLAY_BIT for name in HOLLOW_BASE_PARTS})
    r = CH.convert_character(None, MODEL, [], out_dir, tex_conv, profile, tuple(anim_ids), binders=binders,
                             hidden_parts=set() if variable_loadout else hidden, min_texture_px=PLAYER_MIN_TEXTURE_PX,
                             detail="full" if preview_only else "own")  # the creator shows the face from 1 m
    for mesh, reason in r.stats['skipped_meshes']:
        if str(mesh).split(':')[0] in naked:
            raise ValueError(f"required unequipped body mesh {mesh}: {reason}")
    if any(i in anim_ids for i in (233400,233201,485100)):
        from soulstruct.flver import FLVER
        from .gameplay.critical_resources import bind_alignment_dummy
        path=out_dir/(MODEL+'.dsa')
        data=path.read_bytes();flver=FLVER.from_bytes(binders.flver)
        # 131 (parry) and 132 (cast point of magic anim type 8, clips 6407/6507) hang on the static root.
        for reference in (230,231,246,131,132,228,245):data=bind_alignment_dummy(data,flver,reference)
        path.write_bytes(data)
    if face:r.stats["facegen"] = face_report
    r.stats["armor"] = report
    r.stats["weapons"] = held_report
    r.stats["appearance"] = {'human_parts': ['FC_M_0000','FG_A_0000',f'HR_M_{hair:04d}'], 'hollow_parts': ['FC_M_0000_M','FG_A_0000_M',f'HR_M_{hair:04d}_M'],
                             'human_display_bit': HUMAN_DISPLAY_BIT, 'hollow_display_bit': HOLLOW_DISPLAY_BIT,
                             'hollow_diffuse_source': 'facegen/FaceGen.fgbnd:face_m.bmp',
                             'scope': 'male head/body/armor with source replacement and invisibleFlagNN predicates'}
    r.stats["equipment_attachment_rotations"] = binders.part_local_rotations
    r.stats["shield_attachment_rotations"] = {name: rotation for name, rotation in binders.part_local_rotations.items()
                                            if dict(held)[name] == "L_Weapon"}
    r.stats["bow_attachment"] = {"part": "WP_A_1300", "bone": "L_Weapon", "muzzle_dummy": 2,
                               "tae_dummy_mapping": "a44 TAE2 DummyPolyID 2 -> c0000 FLVER dummy 2, L_Weapon",
                               "weapon_deformation": "source rest mesh; separate weapon limb/string animation unsupported"}
    body = [a for a in armor_ids if int(tables["EquipParamProtector"].rows[a]["equipModelCategory"]) == 2]
    # TAE armor sounds (type b) add the body armor's material to their id
    r.stats["armor_material"] = int(tables["EquipParamProtector"].rows[body[0]]["defenseMaterial"]) if body else 0
    return r
