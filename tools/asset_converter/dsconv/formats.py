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
MAX_PALETTE = 28
SKINNED_STRIDE = 24
CHAR_INFO = struct.Struct("<8sHH3f3f3f3ffI4I")
CHAR_BONE = struct.Struct("<hh12f3f4f24s")
SKIN_BATCH = struct.Struct(f"<HHIIIIf{MAX_PALETTE}H")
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
CHAR_DUMMY = struct.Struct("<HH3f")
# ATK1: behaviorJudgeId, BehaviorParam id, ref id, ref type (0 = AtkParam_Npc, 1 = bullet), hit count,
# dmgLevel, reserved, atkPhys, reserved, reserved; 4 hits: DMY1 index a, b (-1 = sphere at a), radius,
# hitType, pad[3]
CHAR_ATTACK = struct.Struct("<IIIBBBBHHI" + "hhfB3x" * 4)

# Sound bank (maps/<map>/sounds.dsb, see dsm_format.h)
SOUND_MAGIC = fourcc("DSS1")
SOUND_VERSION = 1
SOUND_INFO = struct.Struct("<8I")             # events, variants, samples, sample rate, reserved[4]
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
ANIM_LOOPING, ANIM_ROOT_LOCKED = 1, 2

_EXPECTED_SIZES = {
    "FILE_HEADER": (FILE_HEADER, 32), "SECTION_ENTRY": (SECTION_ENTRY, 16), "MAP_INFO": (MAP_INFO, 128),
    "TEXTURE_ENTRY": (TEXTURE_ENTRY, 48), "MATERIAL": (MATERIAL, 48), "ENV_LIGHT": (ENV_LIGHT, 64),
    "CELL": (CELL, 80), "CHUNK": (CHUNK, 96), "BATCH": (BATCH, 32), "PART": (PART, 64),
    "ENTITY": (ENTITY, 64), "COLLISION_INFO": (COLLISION_INFO, 64), "COLL_TRIANGLE": (COLL_TRIANGLE, 16),
    "COLL_PART": (COLL_PART, 80), "NAV_TRIANGLE": (NAV_TRIANGLE, 16),
    "CHAR_INFO": (CHAR_INFO, 84), "CHAR_BONE": (CHAR_BONE, 104), "SKIN_BATCH": (SKIN_BATCH, 80),
    "CHAR_ANIM": (CHAR_ANIM, 48), "ANIM_KEY": (ANIM_KEY, 16), "TAE_EVENT": (TAE_EVENT, 32),
    "CHAR_INSTANCE": (CHAR_INSTANCE, 72), "CHAR_OBJ_ACTION": (CHAR_OBJ_ACTION, 48), "CHAR_HIT_VOLUME": (CHAR_HIT_VOLUME, 48),
    "CHAR_COMBAT": (CHAR_COMBAT, 48), "CHAR_DUMMY": (CHAR_DUMMY, 16), "CHAR_ATTACK": (CHAR_ATTACK, 72),
    "SOUND_INFO": (SOUND_INFO, 32), "SOUND_EVENT": (SOUND_EVENT, 24), "SOUND_VARIANT": (SOUND_VARIANT, 4),
    "SOUND_SAMPLE": (SOUND_SAMPLE, 80), "AMBIENCE_INFO": (AMBIENCE_INFO, 32),
    "AMBIENT_EMITTER": (AMBIENT_EMITTER, 96), "AMBIENT_STREAM": (AMBIENT_STREAM, 120), "AMBIENT_CONTEXT": (AMBIENT_CONTEXT, 8),
    "CUTSCENE_CAMERA_HEADER": (CUTSCENE_CAMERA_HEADER, 24), "CUTSCENE_CAMERA_TRACK": (CUTSCENE_CAMERA_TRACK, 32),
    "CUTSCENE_CAMERA_TRANSFORM": (CUTSCENE_CAMERA_TRANSFORM, 64), "CUTSCENE_CAMERA_FOV": (CUTSCENE_CAMERA_FOV, 16),
}
for _name, (_s, _size) in _EXPECTED_SIZES.items():
    assert _s.size == _size, f"{_name} is {_s.size} bytes, expected {_size}"

SEC = {name: fourcc(name) for name in (
    "INFO", "TEXT", "MATL", "ENVL", "CELL", "TREF", "CHNK", "BTCH", "PART", "ENTS",
    "CVTX", "CTRI", "CPRT", "GRDO", "GRDI", "NVTX", "NTRI",
    "BONE", "SBAT", "VDAT", "ANIM", "KEYS", "EVNT", "INST", "RMIX", "RMOT", "OACT", "HITV", "CMB1", "DMY1", "ATK1", "BDV1",
    "SINF", "SEVT", "SVAR", "SSMP", "SDAT", "AINF", "AEMT", "ASTR", "ACTX",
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
    if version not in (CHAR_VERSION,CHAR_WEARABLE_VERSION): raise FormatError(f'unsupported character version {version}')
    return read_container(data,CHAR_MAGIC,version)
