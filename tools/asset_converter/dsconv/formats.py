"""Binary layouts shared with the runtime (mirror of src/engine/assets/dsm_format.h).

Every struct is packed little-endian with explicit padding so `struct.calcsize` matches the C++
`static_assert`s. `SceneWriter`/`CollisionWriter` build files; `read_container` parses either file
back for validation and tests.
"""
from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass, field
from typing import NamedTuple


def fourcc(s: str) -> int:
    b = s.encode("ascii")
    assert len(b) == 4
    return b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24)


def fourcc_str(v: int) -> str:
    return bytes([v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, (v >> 24) & 0xFF]).decode("ascii", "replace")


SCENE_MAGIC = fourcc("DSM1")
COLLISION_MAGIC = fourcc("DSC1")
CUTSCENE_CAMERA_MAGIC = fourcc("DCC1")
CUTSCENE_ACTOR_MAGIC = fourcc("DCA1")
CUTSCENE_SOUND_MAGIC = fourcc("DCS1")
SCENE_VERSION = 2
COLLISION_VERSION = 2
CUTSCENE_CAMERA_VERSION = 1
CUTSCENE_ACTOR_VERSION = 1
CUTSCENE_SOUND_VERSION = 1
BVH_MAGIC = fourcc("DSB1")       # collision.bvh sidecar (see dsm_format.h)
BVH_VERSION = 1
BVH_HEADER = struct.Struct("<3f3f6I")   # origin, step, node_count, triangle_count, collision_meta_crc, leaf_size, reserved[2]
BVH_NODE = struct.Struct("<3H3HI")      # mn, mx (uint16), data
BVH_LEAF_BIT = 0x80000000
COLL_PART_SOURCE_FILTER = 4  # DSC2: bits 8..15 preserve the original MSB hit filter
COLL_PART_FILTER_SHIFT = 8
COLL_PART_OBJECT = 1   # CollPart.flags: collision of an MSB object (not the map's own HKX)
COLL_PART_DOOR = 2     # an object that moves as a whole (door, gate): switchable at runtime
COLL_PART_BREAKABLE = 8   # intact breakable prop (with COLL_PART_OBJECT): CollisionWorld::removePart
COLL_PART_NO_CAMERA = 16  # breakable with ObjectParam.isCamHit = 0: skipped by the follow camera
COLL_PART_NEIGHBOUR = 64  # copied from the neighbour map around a border (dsconv.map_seams)
COLL_PART_OTHER_ZONE = 128  # floor of the map's other zone, which loads by itself (dsconv.map_zones)
COLL_PART_ZONE_ONLY = 32  # GroupSwitch plane (source filter 17): only switches visible map groups, solid to no query
ZONE_ONLY_FILTER = 17
NO_TEXTURE = 0xFFFF

FILE_HEADER = struct.Struct("<IHHIIIIII")
SECTION_ENTRY = struct.Struct("<IIII")
CUTSCENE_CAMERA_HEADER = struct.Struct("<IHHIIII")
CUTSCENE_CAMERA_TRACK = struct.Struct("<IiiIIIII")
CUTSCENE_CAMERA_TRANSFORM = struct.Struct("<i15f")
CUTSCENE_CAMERA_FOV = struct.Struct("<i3f")

# Scene sections
MAP_INFO = struct.Struct("<16s16s3f3ff3ffI3fffIIf4I")
TEXTURE_ENTRY = struct.Struct("<32sHHBBBBII")
MATERIAL = struct.Struct("<3HBBBBHf32s")
# Its uint16 in a scene is the way the wind moves the material (foliage_sway.py), 0: not at all.
SWAY_AXES = 8                  # its low bits: a level axis, in eighths of half a turn from +x towards +z of the runtime
SWAY_MOVES, SWAY_VERTICAL = 0x10, 0x20
FLOW_SHIFT = 8                 # its high byte: how its first texture moves (texture_flow.py)
ENV_LIGHT = struct.Struct("<i12f3f")
CELL = struct.Struct("<hhI2I2I2I2I3f3fIIII")
CHUNK = struct.Struct("<3f3f3f3f4IIIIHBBI3I")
BATCH = struct.Struct("<HBBIIII3f")
PART = struct.Struct("<32sB3x3f3fi")
ENTITY = struct.Struct("<32sB3x3ffi8s")

# Collision sections
COLLISION_INFO = struct.Struct("<3f3f2ffII5I")
COLL_TRIANGLE = struct.Struct("<3IHBB")
COLL_PART = struct.Struct("<16s4I4Ii3f3fI")
NAV_TRIANGLE = struct.Struct("<3H3hHH")

# Character file (DSA1)
CHAR_MAGIC = fourcc("DSA1")
CHAR_VERSION = 1
CHAR_WEARABLE_VERSION = 2  # Same sections/layout, Material.reserved permits groups 33..64.
CHAR_COMPACT_KEYS = 0x100  # version bit: clips stored without their constant tracks (dsconv.compact_keys)
MAX_PALETTE = 28
SKINNED_STRIDE = 24
CHAR_INFO = struct.Struct("<8sHH3f3f3f3ffI4I")
CHAR_BONE = struct.Struct("<hh12f3f4f24s")
SKIN_BATCH = struct.Struct(f"<HHIIIIf{MAX_PALETTE}H")
CHAR_LEVEL = struct.Struct("<IIf")             # LOD1, per lighter level and batch: index offset, count, metres it strays
# cutscene_<id>.dst (story_scene.py, gameplay/cutscene/story_scene.h): header, cuts, actors, props, cues, data, texts
# Version 2: cuts carry flags/map (bit 0: the scenery is another map's), props (moving map objects and pieces), bones may be
# scaled across (`wide`), the header counts the props.
STORY_VERSION = 2
STORY_HEADER = struct.Struct("<4s6H4I3f")      # magic, version, cuts, actors, cues, props, turn (degrees), scene, data, texts, crc, origin of the camera
STORY_CUT = struct.Struct("<If8H4I")           # id, seconds, first actor, actors, first cue, cues, first prop, props, flags, map, groups[4]
STORY_ACTOR = struct.Struct("<8sIHHfII")
STORY_PROP = struct.Struct("<16s8siHHIHHfII")  # part, model, entity, map, kind, skeleton, bones, frames, rate, stride, offset
STORY_CUE = struct.Struct("<HxxIIffI")
STORY_BONE = struct.Struct("<4f3f3f4H")        # q, t, scale, offsets of turns / moves / scale rows, wide (scale rows of 3 floats)
STORY_CUT_ELSEWHERE = 1
STORY_PROP_OBJECT, STORY_PROP_PIECE = 0, 1
CHAR_BONE_SPHERE = struct.Struct("<3ff")       # BSP1, per bone: bind-pose sphere round the vertices it moves, radius -1: none
CHAR_ANIM = struct.Struct("<IHHfffIII16s")
ANIM_KEY = struct.Struct("<4h3hh")
TAE_EVENT = struct.Struct("<IffHH16s")
CHAR_INSTANCE = struct.Struct("<32s3ff4IiI")
CHAR_ROOT_MOTION = struct.Struct("<II")       # optional RMIX: first sample, count (0 = none)
ROOT_MOTION_SAMPLE = struct.Struct("<4f")     # optional RMOT: x, y, z (runtime, model space), yaw
# optional OACT (animated objects): player anim, object anim, valid distance (m), player / object angle
# (degrees), dummy position[3] and forward[3] (runtime model space, forward unit + horizontal), reserved
CHAR_OBJ_ACTION = struct.Struct("<IIfff3f3fI")
# optional HITV (characters): bone, flags (0 = always, else 1 + the display-mask bit that shows the weapon), segment
# a[3], b[3] (runtime model space of the bind pose), radius, name
CHAR_HIT_VOLUME = struct.Struct("<HH3f3ff16s")
# optional combat data of an NPC model (converter --char-combat, see combat_data.py); a new layout gets a
# new fourcc (CMB2, ...) and loaders accept the ones they know:
# CMB1 (one record): NpcParam id, behaviorVariationId, hp, teamType, weight, turnVellocity (deg/s),
# hitRadius, hitHeight, hitYOffset (m), reserved[4]
CHAR_COMBAT = struct.Struct("<IIIHHffff4I")
# DMY1: FLVER dummy reference id, bone it follows, position (runtime model space of the bind pose)
DUMMY_AHEAD = 0x8000  # id bit: the point one metre along the forward of the dummy with the rest of the id
CHAR_DUMMY = struct.Struct("<HH3f")
# ATK1: behaviorJudgeId, BehaviorParam id, ref id, ref type (0 = AtkParam_Npc, 1 = bullet), hit count,
# dmgLevel, reserved, atkPhys, reserved, reserved; 4 hits: DMY1 index a, b (-1 = sphere at a), radius,
# hitType, pad[3]
CHAR_ATTACK = struct.Struct("<IIIBBBBHHI" + "hhfB3x" * 4)

# Enemy placements of a map without a hand-written module (maps/<map>/encounters.dse, see dsm_format.h)
SEAM_MAGIC = fourcc("DSW1")
SEAM_VERSION = 1
MAP_SEAM = struct.Struct("<I6fII")                       # world_maps id, box, first triangle, count
SEAM_TRIANGLE = struct.Struct("<9f")

ENCOUNTER_MAGIC = fourcc("DSN1")
ENCOUNTER_VERSION = 1
ENCOUNTER_NPC = struct.Struct("<16s8si10I15I20f")     # part, model, entity, key .. flags, attack count, clips, floats
ENCOUNTER_ATTACK = struct.Struct("<I6fBBBB")          # AtkParam_Npc id, damage, stamina, poise, unblockable, attribute, level, reaches a dodging player
ENCOUNTER_SHOT = struct.Struct("<3I15fI")             # one Bullet row (ENCOUNTER_SHOT_FIELDS)
ENCOUNTER_SHOT_FIELDS = ("bullet", "attack", "child", "speed", "acceleration", "max_speed", "gravity", "range",
                         "far_acceleration", "far_gravity", "lifetime", "radius", "launch_pitch", "blast_radius",
                         "blast_max_radius", "blast_spread", "blast_lifetime", "homing", "penetrate")
ENCOUNTER_LOT = struct.Struct("<6I")                  # actor key, ItemLotParam id, flag, first slot, slots, rarity
ENCOUNTER_SLOT = struct.Struct("<5I")                 # category, item, count, weight, flag
ENCOUNTER_STANCE = struct.Struct("<4I")  # key, effect, clip offset, flags: initial 1, awake only on a wet floor 2
ENCOUNTER_BOSS = struct.Struct("<3Iif")  # key, defeat flag, souls, name text, degrees per second
# key, eight attributes (CharaInitParam order of the game's level-up screen), level, humanity, added stamina a second,
# weapons (right, second right, left, second left), armour (head to legs), spells
ENCOUNTER_HUMAN = struct.Struct("<I8BHBBf4I4I5I")
ENCOUNTER_SPEAKER = struct.Struct("<II32s")  # key, talk script, name to show
# entity, revivals, most alive, least and most at a time, seconds least and most, first ones, places, keys; then the lists
ENCOUNTER_SPAWNER = struct.Struct("<ii3I2f3I24f32I")
ENCOUNTER_MUTE = struct.Struct("<3I")        # boss key, effect of the script, hundreds of the attacks it ends
ENCOUNTER_RATES = struct.Struct("<I14f")     # NpcParam id, then the fields of ENCOUNTER_RATE_FIELDS
ENCOUNTER_RATE_FIELDS = dict(health=1, stamina=1, attack=4, attack_stamina=1, defense=4, taken=3)
ENCOUNTER_BEHAVIOR = struct.Struct("<4I")    # BehaviorParam row an event script uses, its AtkParam_Npc row, its Bullet row (one of them 0), bit 0: hurts both sides
ENCOUNTER_HEAL = struct.Struct("<I3f")       # effect of a clip, share of the maximum health at a time, seconds between, seconds it lasts
ENCOUNTER_ANCHOR = struct.Struct("<I4f32s")  # a place that speaks: talk script, position, yaw, name to show

# Event script of a map without a hand-written module (maps/<map>/events.dsq, see dsm_format.h)
EVENT_MAGIC = fourcc("DSQ1")
EVENT_VERSION = 1
EVENT_INFO = struct.Struct("<4I")                        # world_maps id, reserved[3]
EVENT_ROW = struct.Struct("<IIHBB")                      # id, first instruction, count, rest behaviour, condition slots
EVENT_INSTRUCTION = struct.Struct("<HBBIHBB")            # category, index, argument bytes, argument offset, first parameter, count, pad
EVENT_PARAMETER = struct.Struct("<4B")                   # write offset, read offset, bytes, pad
EVENT_START = struct.Struct("<HBBiI")                    # event row, argument bytes, started by the game, slot, argument offset
EVENT_REGION = struct.Struct("<iI3f2f2f3f")              # entity, shape, position, world XZ of its x axis and z axis, size
EVENT_REGION_POINT, EVENT_REGION_SPHERE, EVENT_REGION_CYLINDER, EVENT_REGION_BOX = range(4)
EVENT_OBJECT = struct.Struct("<i16s3f4fhhHHHH")          # entity, part, position, rotation, MSB clip, model row, first dummy, dummies, flags, pad
EVENT_OBJECT_ACTOR, EVENT_OBJECT_CHEST = 1, 2            # objs/ instance; its body stays solid when it opens
EVENT_DUMMY = struct.Struct("<i3f3fi")                   # reference id, object-local position and forward, LIFT row it rides (-1)
EVENT_RIDER_BYTES = 24                                   # DBON, one a DUMY row: name of the bone of the object it moves with, empty: none
EVENT_CLIP = struct.Struct("<HHfI")                      # model row, clip id, seconds, flags
EVENT_LIFT = struct.Struct("<IffI16s24s")                # OBJC row, lowest and highest offset, flags, collision part, bone
EVENT_LIFT_GATE = 1                                      # it blocks only while its bone is in the bind place
EVENT_LIFT_BELT, EVENT_LIFT_TURNED = 2, 4                # only while its bone is level; upside down (lifts.py)
EVENT_LIFT_SPINS = 8                                     # it turns with its bone about the upright axis there
EVENT_CLIP_OPENS = 1                                     # its last pose leaves the place the body blocks
EVENT_ACT = struct.Struct("<i3I2i3f2i4hi")               # one MSB ObjAct with its ObjActParam row, see EventObjAct
EVENT_BREAKABLE = struct.Struct("<Ih2B6f")               # OBJC row, hp, defense, breakable flags, box centre and half
EVENT_LADDER = struct.Struct("<i3f")                     # entity, foot position
EVENT_SWITCH = struct.Struct("<i16s")                    # entity, map collision part
EVENT_VFX = struct.Struct("<iI3f2f")                     # entity, FXR id, position, XZ of its forward
EVENT_TREASURE = struct.Struct("<ii2I3f3fI")            # part entity, OBJC row, item lots, place, shine, flags
EVENT_TREASURE_HIDDEN, EVENT_TREASURE_CHEST = 1, 2
EVENT_TRAVEL = struct.Struct("<iI3ff")                  # region, map it lies in, arrival position and player yaw
EVENT_TEXT = struct.Struct("<iI")                        # message id, offset of its UTF-8 text in TXTD

# Every item and item lot of the game (items/catalog.dsi) and what a menu shows of an item (items/details.dsi)
ITEM_MAGIC = fourcc("DSI1")
ITEM_DETAIL_MAGIC = fourcc("DSI2")
ITEM_VERSION = 1
ITEM_ROW = struct.Struct("<IIHHBBH")                     # key, name offset, icon and caption row, stack, category, kind, sort
ITEM_LOT = struct.Struct("<IIHBB")                       # ItemLotParam id, flag, first slot, slots, rarity
ITEM_LOT_SLOT = struct.Struct("<IIHBB")                  # item key (0: nothing), flag, weight, count, uses item discovery
ITEM_CAPTION = 128                                       # bytes of one caption, zero filled
ITEM_ICON = 32                                           # RGBA4 texels, tiled; the picture is its top-left 27 x 30

# Talk scripts: maps/<map>/talk.dtk (src/engine/assets/dsm_format.h, dsconv/gameplay/talk_scripts.py).
TALK_MAGIC = fourcc("DTK1")
TALK_VERSION = 2
TALK_SCRIPT = struct.Struct("<I4H")                      # talk id, first state, states, start state row, pad
TALK_STATE = struct.Struct("<3H4B")                      # id, first command, first transition, enter, exit, transitions, pad
TALK_COMMAND = struct.Struct("<BBH")                     # op, arguments, first argument
TALK_TRANSITION = struct.Struct("<HHI")                  # next state row, code words, first code word
TALK_LINE = struct.Struct("<IiI")                        # TalkParam row, voice id, text offset
TALK_TEXT = struct.Struct("<iI")                         # text id, text offset
TALK_SHOP = struct.Struct("<5IhBB")                      # row, item key, price, flag, trade goods, quantity, trade count, pad

# Sound bank (maps/<map>/sounds.dsb, see dsm_format.h)
SOUND_MAGIC = fourcc("DSS1")
SOUND_VERSION = 1
SOUND_INFO = struct.Struct("<8I")             # events, variants, samples, sample rate, flags, reserved[3]
SOUND_BANK_STREAMED = 1                       # samples are read when they are played (audio/sample_cache.h)
SOUND_SAMPLE_KEEP = 1                         # of a streamed bank: read ahead
SOUND_EVENT = struct.Struct("<BBHIHHfff")      # type, pad, material (0xFFFF any), id, first/count variants, volume, min/max distance
SOUND_VARIANT = struct.Struct("<HH")           # sample, weight
SOUND_SAMPLE = struct.Struct("<IIIHH16hHhhH24s")  # SDAT offset, bytes, PCM samples, rate, flags, coefs, ps, hist1, hist2, pad, name

# Ambience (maps/<map>/ambience.dsb, see dsm_format.h): emitters, streams, block contexts; block data after the metadata
AMBIENCE_MAGIC = fourcc("DSE1")
AMBIENCE_VERSION = 1
AMBIENCE_INFO = struct.Struct("<8I")           # emitters, streams, block frames, sample rate, contexts, reserved[3]
AMBIENT_EMITTER = struct.Struct("<IHBB3f3f9ffff16s")  # sound id, stream, shape, pad, centre, half extents / radius, rotation, volume, min/max distance, name
AMBIENT_STREAM = struct.Struct("<IIIIHHII16h16h24sI")  # file offset, bytes, samples, blocks, channels, rate, loop start, first context, coefs x2, name, pad
AMBIENT_CONTEXT = struct.Struct("<HhhH")       # predictor/scale, hist1, hist2, pad (per block and channel)
AMBIENT_PLACE = struct.Struct("<Ii3f3f")       # object sound id (sounds.dsb), entity, centre, radius, stop distance, gain
ANIM_LOOPING, ANIM_ROOT_LOCKED = 1, 2
ANIM_EXTERNAL = 4  # no keys here: those of the clip with this id in c0000.dsa; key_offset is their CRC-32
ANIM_COMPACT = 8  # CHAR_COMPACT_KEYS: key_offset is a compact block, CKYS has its animated channels

_EXPECTED_SIZES = {
    "FILE_HEADER": (FILE_HEADER, 32), "SECTION_ENTRY": (SECTION_ENTRY, 16), "MAP_INFO": (MAP_INFO, 128),
    "TEXTURE_ENTRY": (TEXTURE_ENTRY, 48), "MATERIAL": (MATERIAL, 48), "ENV_LIGHT": (ENV_LIGHT, 64),
    "CELL": (CELL, 80), "CHUNK": (CHUNK, 96), "BATCH": (BATCH, 32), "PART": (PART, 64),
    "ENTITY": (ENTITY, 64), "COLLISION_INFO": (COLLISION_INFO, 64), "COLL_TRIANGLE": (COLL_TRIANGLE, 16),
    "COLL_PART": (COLL_PART, 80), "NAV_TRIANGLE": (NAV_TRIANGLE, 16),
    "CHAR_INFO": (CHAR_INFO, 84), "CHAR_BONE": (CHAR_BONE, 104), "SKIN_BATCH": (SKIN_BATCH, 80),
    "CHAR_LEVEL": (CHAR_LEVEL, 12), "CHAR_BONE_SPHERE": (CHAR_BONE_SPHERE, 16),
    "CHAR_ANIM": (CHAR_ANIM, 48), "ANIM_KEY": (ANIM_KEY, 16), "TAE_EVENT": (TAE_EVENT, 32),
    "CHAR_INSTANCE": (CHAR_INSTANCE, 72), "CHAR_OBJ_ACTION": (CHAR_OBJ_ACTION, 48), "CHAR_HIT_VOLUME": (CHAR_HIT_VOLUME, 48),
    "CHAR_COMBAT": (CHAR_COMBAT, 48), "CHAR_DUMMY": (CHAR_DUMMY, 16), "CHAR_ATTACK": (CHAR_ATTACK, 72),
    "SOUND_INFO": (SOUND_INFO, 32), "SOUND_EVENT": (SOUND_EVENT, 24), "SOUND_VARIANT": (SOUND_VARIANT, 4),
    "SOUND_SAMPLE": (SOUND_SAMPLE, 80), "AMBIENCE_INFO": (AMBIENCE_INFO, 32),
    "AMBIENT_EMITTER": (AMBIENT_EMITTER, 96), "AMBIENT_STREAM": (AMBIENT_STREAM, 120), "AMBIENT_CONTEXT": (AMBIENT_CONTEXT, 8),
    "AMBIENT_PLACE": (AMBIENT_PLACE, 32),
    "CUTSCENE_CAMERA_HEADER": (CUTSCENE_CAMERA_HEADER, 24), "CUTSCENE_CAMERA_TRACK": (CUTSCENE_CAMERA_TRACK, 32),
    "CUTSCENE_CAMERA_TRANSFORM": (CUTSCENE_CAMERA_TRANSFORM, 64), "CUTSCENE_CAMERA_FOV": (CUTSCENE_CAMERA_FOV, 16),
}
for _name, (_s, _size) in _EXPECTED_SIZES.items():
    assert _s.size == _size, f"{_name} is {_s.size} bytes, expected {_size}"

SEC = {name: fourcc(name) for name in (
    "INFO", "TEXT", "MATL", "ENVL", "CELL", "TREF", "CHNK", "BTCH", "PART", "ENTS",
    "CVTX", "CTRI", "CPRT", "GRDO", "GRDI", "NVTX", "NTRI",
    "BONE", "SBAT", "VDAT", "ANIM", "KEYS", "EVNT", "INST", "RMIX", "RMOT", "OACT", "HITV", "CMB1", "DMY1", "ATK1", "BDV1", "LOD1", "BSP1",
    "SINF", "SEVT", "SVAR", "SSMP", "SDAT", "AINF", "AEMT", "ASTR", "ACTX", "AENT", "APLC",
)}

# Material / vertex enums (keep in sync with dsm_format.h)
MAT_LIGHTMAP, MAT_LIGHTMAP_BLEND2, MAT_UNLIT, MAT_LIT = range(4)
BLEND_OPAQUE, BLEND_ALPHATEST, BLEND_ALPHA, BLEND_ADD = range(4)
PASS_BACKGROUND, PASS_OPAQUE, PASS_TRANSPARENT = range(3)
VF_LIGHTMAP, VF_BLEND2 = 0, 1
VERTEX_STRIDE = {VF_LIGHTMAP: 24, VF_BLEND2: 28}
CAT_MAP_PIECE, CAT_OBJECT, CAT_MARKER, CAT_BACKGROUND = range(4)
PART_MAP_PIECE, PART_OBJECT, PART_MARKER = range(3)
ENT_PLAYER_START, ENT_CHARACTER, ENT_TREASURE, ENT_SPAWN_POINT = range(4)
TEX_DIFFUSE, TEX_LIGHTMAP, TEX_BUILTIN = range(3)
TEX_HAS_ALPHA = 1
CELL_ALWAYS_LOADED = 1

# GPU_TEXCOLOR values from citro3d/libctru (gpu enums)
GPU_RGBA8, GPU_RGB8, GPU_RGBA5551, GPU_RGB565, GPU_RGBA4 = 0, 1, 2, 3, 4
GPU_LA8, GPU_HILO8, GPU_L8, GPU_A8, GPU_LA4, GPU_L4, GPU_A4 = 5, 6, 7, 8, 9, 10, 11
GPU_ETC1, GPU_ETC1A4 = 12, 13


# Breakables sidecar maps/<map>/breakables.dbk (src/engine/assets/breakable_format.h)
BREAKABLE_MAGIC = fourcc("DBK1")
BREAKABLE_VERSION = 1
NO_DEBRIS_MODEL = 0xFFFF
BREAKABLE_KNOWN_FLAGS = 7                       # kBrkPlayerCollide | kBrkChrHit | kBrkCamHit
# magic, version, map, record/run/model/piece counts, scene meta crc, collision meta crc, table hash, payload crc
BREAKABLE_HEADER = struct.Struct("<IHH8I")
# entity_id, model, debris_model, coll_part, sound_event, hp, defense, flags, first_run, run_count,
# position[3], rotation[4], box_center[3], box_half[3]
BREAKABLE_RECORD = struct.Struct("<iHHIIhBBII3f4f3f3f")
BREAKABLE_RUN = struct.Struct("<IIIHH")         # cell, batch, first_index, index_count, breakable
DEBRIS_MODEL = struct.Struct("<HHIIII")         # model, piece_count, first_piece, pack_offset, pack_bytes, texture_count
DEBRIS_PIECE = struct.Struct("<HBB3f2f")        # bone, fixed, reserved, centre[3], radius, mass


class BreakableRecord(NamedTuple):
    """One breakable prop; first_run/run_count are derived by pack_breakables from the run list."""
    entity_id: int
    model: int
    debris_model: int      # index into the models list, or NO_DEBRIS_MODEL
    coll_part: int
    sound_event: int
    hp: int
    defense: int
    flags: int
    position: tuple
    rotation: tuple        # x, y, z, w
    box_center: tuple
    box_half: tuple


def breakable_table_hash(records) -> int:
    """CRC-32 over each record's entity_id (i32) and model (u16), little-endian, in order."""
    crc = 0
    for r in records:
        crc = zlib.crc32(struct.pack("<iH", r[0], r[1]), crc)
    return crc & 0xFFFFFFFF


def pack_breakables(map_id: int, scene_meta_crc32: int, collision_crc32: int, records, runs, models, pieces) -> bytes:
    """Serialise breakables.dbk. records: BreakableRecord; runs: (cell, batch, first_index, index_count,
    breakable) sorted by (breakable, cell, batch, first_index); models: (model, piece_count, first_piece,
    pack_offset, pack_bytes, texture_count); pieces: (bone, fixed, reserved, centre, radius, mass)."""
    runs = [tuple(r) for r in runs]
    if runs != sorted(runs, key=lambda r: (r[4], r[0], r[1], r[2])):
        raise FormatError("breakable runs are not sorted by (breakable, cell, batch, first_index)")
    firsts = [0] * len(records)
    counts = [0] * len(records)
    for k, run in enumerate(runs):
        if not 0 <= run[4] < len(records):
            raise FormatError(f"run {k} names breakable {run[4]} of {len(records)}")
        if counts[run[4]] == 0:
            firsts[run[4]] = k
        counts[run[4]] += 1
    nxt = 0
    for i in range(len(records)):  # records without runs sit at the current end of the table
        if counts[i] == 0:
            firsts[i] = nxt
        nxt = firsts[i] + counts[i]
    payload = bytearray()
    for i, r in enumerate(records):
        payload += BREAKABLE_RECORD.pack(r.entity_id, r.model, r.debris_model, r.coll_part, r.sound_event, r.hp,
                                         r.defense, r.flags, firsts[i], counts[i], *r.position, *r.rotation,
                                         *r.box_center, *r.box_half)
    for run in runs:
        payload += BREAKABLE_RUN.pack(*run)
    for m in models:
        payload += DEBRIS_MODEL.pack(*m)
    for p in pieces:
        payload += DEBRIS_PIECE.pack(p[0], p[1], p[2], *p[3], p[4], p[5])
    header = BREAKABLE_HEADER.pack(BREAKABLE_MAGIC, BREAKABLE_VERSION, map_id, len(records), len(runs), len(models),
                                   len(pieces), scene_meta_crc32, collision_crc32, breakable_table_hash(records),
                                   zlib.crc32(bytes(payload)) & 0xFFFFFFFF)
    return header + bytes(payload)


def fixed_str(s: str, n: int) -> bytes:
    b = s.encode("ascii", "replace")[: n - 1]
    return b + b"\0" * (n - len(b))


def align(n: int, a: int) -> int:
    return (n + a - 1) // a * a


@dataclass
class Section:
    tag: str
    payload: bytes
    count: int


class ContainerWriter:
    """Writes header + section table + 4-byte aligned section payloads + optional trailing blobs."""

    def __init__(self, magic: int, version: int):
        self.magic = magic
        self.version = version
        self.sections: list[Section] = []
        self.blobs: list[bytes] = []

    def add_section(self, tag: str, payload: bytes, count: int):
        self.sections.append(Section(tag, payload, count))

    def add_blob(self, data: bytes) -> int:
        """Queue a streamed blob; returns its index. Offsets are resolved by `blob_offsets()`."""
        self.blobs.append(data)
        return len(self.blobs) - 1

    def layout(self) -> tuple[list[int], int, list[int], int]:
        """Return (section offsets, meta_end, blob offsets, file size). Blobs are 16-byte aligned."""
        off = FILE_HEADER.size + SECTION_ENTRY.size * len(self.sections)
        sec_offsets = []
        for s in self.sections:
            off = align(off, 4)
            sec_offsets.append(off)
            off += len(s.payload)
        meta_end = align(off, 4)
        blob_offsets = []
        off = meta_end
        for b in self.blobs:
            off = align(off, 16)
            blob_offsets.append(off)
            off += len(b)
        return sec_offsets, meta_end, blob_offsets, align(off, 4)

    def build(self) -> bytes:
        sec_offsets, meta_end, blob_offsets, file_size = self.layout()
        out = bytearray(file_size)
        table_off = FILE_HEADER.size
        for i, (s, so) in enumerate(zip(self.sections, sec_offsets)):
            SECTION_ENTRY.pack_into(out, table_off + i * SECTION_ENTRY.size, fourcc(s.tag), so, len(s.payload), s.count)
            out[so:so + len(s.payload)] = s.payload
        for b, bo in zip(self.blobs, blob_offsets):
            out[bo:bo + len(b)] = b
        crc = zlib.crc32(bytes(out[FILE_HEADER.size:meta_end])) & 0xFFFFFFFF
        FILE_HEADER.pack_into(out, 0, self.magic, self.version, FILE_HEADER.size, file_size,
                              len(self.sections), FILE_HEADER.size, meta_end, crc, 0)
        return bytes(out)


class FormatError(ValueError):
    pass


@dataclass
class Container:
    magic: int
    version: int
    file_size: int
    meta_end: int
    sections: dict[str, tuple[int, int, int]] = field(default_factory=dict)  # tag -> (offset, size, count)
    data: bytes = b""

    def section(self, tag: str, rec: struct.Struct | None = None, required=True):
        if tag not in self.sections:
            if required:
                raise FormatError(f"missing section {tag}")
            return []
        off, size, count = self.sections[tag]
        if rec is None:
            return self.data[off:off + size], count
        if size != rec.size * count:
            raise FormatError(f"section {tag}: size {size} != {count} * {rec.size}")
        return [rec.unpack_from(self.data, off + i * rec.size) for i in range(count)]


def read_container(data: bytes, magic: int, version: int) -> Container:
    """Parse and bounds-check header and section table (same rules as the runtime loader)."""
    if len(data) < FILE_HEADER.size:
        raise FormatError("file shorter than header")
    m, ver, hsize, fsize, nsec, table_off, meta_end, crc, _flags = FILE_HEADER.unpack_from(data, 0)
    if m != magic:
        raise FormatError(f"bad magic {fourcc_str(m)!r}")
    if ver != version and not (magic == SCENE_MAGIC and version == SCENE_VERSION and ver == 3):
        raise FormatError(f"unsupported version {ver}")
    if hsize != FILE_HEADER.size or table_off != FILE_HEADER.size:
        raise FormatError("bad header size")
    if fsize != len(data):
        raise FormatError(f"file_size {fsize} != actual {len(data)}")
    if nsec > 64 or table_off + nsec * SECTION_ENTRY.size > meta_end or meta_end > fsize:
        raise FormatError("bad section table / meta_end")
    if zlib.crc32(data[FILE_HEADER.size:meta_end]) & 0xFFFFFFFF != crc:
        raise FormatError("metadata CRC mismatch")
    c = Container(m, ver, fsize, meta_end, data=data)
    for i in range(nsec):
        tag, off, size, count = SECTION_ENTRY.unpack_from(data, table_off + i * SECTION_ENTRY.size)
        if off % 4 or off < table_off + nsec * SECTION_ENTRY.size or off + size > meta_end:
            raise FormatError(f"section {fourcc_str(tag)} out of bounds")
        c.sections[fourcc_str(tag)] = (off, size, count)
    return c


def parse_t3x_header(data: bytes) -> dict:
    """Parse the tex3ds .t3x header: u16 numSubTextures, u8 {w_log2-3:3, h_log2-3:3, type:1}, u8 format,
    u8 extra mipmap levels."""
    if len(data) < 5:
        raise FormatError("t3x too short")
    num_sub, bits, fmt, mips = struct.unpack_from("<HBBB", data, 0)
    return {"subtextures": num_sub, "width": 8 << (bits & 7), "height": 8 << ((bits >> 3) & 7),
            "cube": bool(bits & 0x40), "format": fmt, "mip_levels": mips + 1}


def read_collision(data: bytes) -> Container:
    """DSC1/2 share geometry layout; only DSC2 carries source-filter semantics."""
    if len(data) < FILE_HEADER.size:
        raise FormatError("file shorter than header")
    version = FILE_HEADER.unpack_from(data)[1]
    if version not in (1, COLLISION_VERSION):
        raise FormatError(f"unsupported collision version {version}")
    return read_container(data, COLLISION_MAGIC, version)


def read_character(data: bytes) -> Container:
    """Read supported DSA versions; preserve the version when rewriting metadata."""
    if len(data) < FILE_HEADER.size: raise FormatError('file shorter than header')
    version=FILE_HEADER.unpack_from(data)[1]
    if version in (CHAR_VERSION|CHAR_COMPACT_KEYS,CHAR_WEARABLE_VERSION|CHAR_COMPACT_KEYS):
        from .compact_keys import expand
        return read_character(expand(data))
    if version not in (CHAR_VERSION,CHAR_WEARABLE_VERSION): raise FormatError(f'unsupported character version {version}')
    return read_container(data,CHAR_MAGIC,version)
