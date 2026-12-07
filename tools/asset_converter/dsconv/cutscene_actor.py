"""Export source-driven REMO actor root and armature-space pose tracks.

This is deliberately separate from DSA: REMO HKX poses have already been resolved by Soulstruct
into per-part armature space, while the part root transform is a separate world-space track.
"""
from __future__ import annotations

import math
import re
import struct
import zlib
from dataclasses import dataclass
from pathlib import Path

from .character import mirror_q, mirror_t
from .coords import MIRROR
from .formats import CUTSCENE_ACTOR_MAGIC as MAGIC, CUTSCENE_ACTOR_VERSION as VERSION

HEADER = struct.Struct("<IHHIIIIII")
ACTOR = struct.Struct("<IIiiffIIII24s24s")
BONE = struct.Struct("<24s24s")
ROOT_SAMPLE = struct.Struct("<f3f4f")
POSE_SAMPLE = struct.Struct("<3f4f3f")
MAX_ACTORS = 256
MAX_BONES = 256
MAX_SAMPLES = 4096
MAX_FILE_BYTES = 8 * 1024 * 1024
TICK_RATE = 30.0
ROOT_Y_ORIGIN = 200.0
OBJECT_VERSION = 2  # v1 actor layout, plus explicit root-only source object tracks


@dataclass(frozen=True)
class ActorBone:
    name: str
    parent: str


@dataclass(frozen=True)
class ActorFrame:
    time: float
    root_position: tuple[float, float, float]
    root_rotation: tuple[float, float, float, float]
    poses: tuple[tuple[float, float, float, float, float, float, float, float, float, float], ...]


@dataclass(frozen=True)
class ActorTrack:
    cut_id: int
    entity_id: int
    start_tick: int
    end_tick: int
    root_name: str
    model_name: str
    bones: tuple[ActorBone, ...]
    frames: tuple[ActorFrame, ...]


def _fixed_name(name: str) -> bytes:
    raw = name.encode("ascii")
    if not raw or len(raw) >= 24:
        raise ValueError(f"REMO name is empty or too long: {name!r}")
    return raw + bytes(24 - len(raw))


def _finite(values) -> bool:
    return all(math.isfinite(float(v)) for v in values)


def _validate_track(t: ActorTrack) -> None:
    player_binding = t.entity_id == 0 and t.root_name == "c0000_0000" and t.model_name == "c0000"
    if t.cut_id < 1 or t.cut_id > 9998 or (t.entity_id <= 0 and not player_binding):
        raise ValueError("invalid REMO actor cut/entity identifier")
    if t.start_tick > t.end_tick or not t.frames or len(t.frames) > MAX_SAMPLES:
        raise ValueError("invalid REMO actor time range/sample count")
    object_binding = t.model_name.startswith('o') and (
        t.root_name == t.model_name or t.root_name.startswith(t.model_name + '_'))
    if (not t.bones and not object_binding) or len(t.bones) > MAX_BONES:
        raise ValueError("invalid REMO actor bone count")
    _fixed_name(t.root_name)
    _fixed_name(t.model_name)
    names = [b.name for b in t.bones]
    if len(set(names)) != len(names):
        raise ValueError("duplicate REMO pose bone name")
    for bone in t.bones:
        _fixed_name(bone.name)
        if bone.parent:
            _fixed_name(bone.parent)
            if bone.parent not in names and bone.parent != t.root_name:
                raise ValueError(f"missing source bone parent {bone.parent!r} for {bone.name!r}")
    previous = -math.inf
    for f in t.frames:
        if not math.isfinite(f.time) or f.time < previous or not _finite(f.root_position + f.root_rotation):
            raise ValueError("invalid or unordered REMO root sample")
        previous = f.time
        if abs(sum(q * q for q in f.root_rotation) - 1.0) > 0.02:
            raise ValueError("non-unit REMO root quaternion")
        if len(f.poses) != len(t.bones):
            raise ValueError("REMO pose sample does not match bone table")
        for p in f.poses:
            if not _finite(p) or abs(sum(q * q for q in p[3:7]) - 1.0) > 0.02:
                raise ValueError("invalid REMO bone transform")
    if abs(t.frames[0].time) > 1e-5 or abs(t.frames[-1].time - (t.end_tick - t.start_tick) / TICK_RATE) > 0.002:
        raise ValueError("REMO samples do not span the source cut interval")


def encode_tracks(tracks: tuple[ActorTrack, ...] | list[ActorTrack], version: int = VERSION) -> bytes:
    if not tracks or len(tracks) > MAX_ACTORS:
        raise ValueError("invalid REMO actor track count")
    ordered = sorted(tracks, key=lambda t: (t.cut_id, t.entity_id, t.root_name))
    if list(tracks) != ordered:
        raise ValueError("REMO actor tracks must be ordered")
    if len({(t.cut_id, t.entity_id) for t in tracks}) != len(tracks):
        raise ValueError("duplicate REMO actor binding")
    table_end = HEADER.size + len(tracks) * ACTOR.size
    payload = bytearray()
    rows = []
    for t in tracks:
        _validate_track(t)
        bone_offset = table_end + len(payload)
        for b in t.bones:
            payload += BONE.pack(_fixed_name(b.name), _fixed_name(b.parent) if b.parent else bytes(24))
        frame_offset = table_end + len(payload)
        for f in t.frames:
            payload += ROOT_SAMPLE.pack(f.time, *f.root_position, *f.root_rotation)
            for p in f.poses:
                payload += POSE_SAMPLE.pack(*p)
        rows.append(ACTOR.pack(t.cut_id, t.entity_id, t.start_tick, t.end_tick, t.frames[0].time,
                               t.frames[-1].time, len(t.frames), len(t.bones), frame_offset, bone_offset,
                               _fixed_name(t.root_name), _fixed_name(t.model_name)))
    body = b"".join(rows) + payload
    if HEADER.size + len(body) > MAX_FILE_BYTES:
        raise ValueError("REMO actor data exceeds runtime sidecar size limit")
    data = HEADER.pack(MAGIC, version, HEADER.size, HEADER.size + len(body), len(tracks), table_end,
                       zlib.crc32(body) & 0xFFFFFFFF, 0, 0) + body
    validate_tracks(data)
    return data


def _read_name(raw: bytes) -> str:
    name = raw.split(b"\0", 1)[0]
    try:
        return name.decode("ascii")
    except UnicodeDecodeError as ex:
        raise ValueError("invalid REMO name encoding") from ex


def validate_tracks(data: bytes) -> dict:
    if len(data) < HEADER.size or len(data) > MAX_FILE_BYTES:
        raise ValueError("truncated REMO actor header")
    magic, version, hsize, fsize, count, table_offset, crc, flags, reserved = HEADER.unpack_from(data)
    if magic != MAGIC or version not in (VERSION, OBJECT_VERSION):
        raise ValueError("REMO actor magic/version mismatch")
    if hsize != HEADER.size or fsize != len(data) or table_offset != HEADER.size + count * ACTOR.size:
        raise ValueError("invalid REMO actor header bounds")
    if count == 0 or count > MAX_ACTORS or flags or reserved:
        raise ValueError("invalid REMO actor header values")
    if zlib.crc32(data[HEADER.size:]) & 0xFFFFFFFF != crc:
        raise ValueError("REMO actor checksum mismatch")
    ranges = []
    previous = None
    for i in range(count):
        fields = ACTOR.unpack_from(data, HEADER.size + i * ACTOR.size)
        cut, entity, start_tick, end_tick, start, end, nframes, nbones, frame_off, bone_off, root, model = fields
        key = (cut, entity)
        if previous is not None and key <= previous:
            raise ValueError("unordered or duplicate REMO actor binding")
        previous = key
        if cut < 1 or cut > 9998 or start_tick > end_tick or not math.isfinite(start) or not math.isfinite(end):
            raise ValueError("invalid REMO actor metadata")
        if nframes == 0 or nframes > MAX_SAMPLES or nbones > MAX_BONES:
            raise ValueError("REMO actor count exceeds bounds")
        root_name, model_name = _read_name(root), _read_name(model)
        if nbones == 0 and (version != OBJECT_VERSION or not model_name.startswith('o') or
                            not (root_name == model_name or root_name.startswith(model_name + '_'))):
            raise ValueError('root-only tracks require a v2 source object binding')
        if entity == 0 and (root_name != "c0000_0000" or model_name != "c0000"):
            raise ValueError("zero entity ID is reserved for the source REMO player root c0000_0000")
        bone_size = nbones * BONE.size
        frame_stride = ROOT_SAMPLE.size + nbones * POSE_SAMPLE.size
        frame_size = nframes * frame_stride
        for off, size in ((bone_off, bone_size), (frame_off, frame_size)):
            if off < table_offset or off > len(data) or size > len(data) - off:
                raise ValueError("REMO actor payload out of bounds")
            ranges.append((off, off + size))
        if abs(start) > 1e-5 or abs((end - start) - (end_tick - start_tick) / TICK_RATE) > 0.002:
            raise ValueError("REMO actor duration/tick mismatch")
        names = []
        for b in range(nbones):
            raw_name, raw_parent = BONE.unpack_from(data, bone_off + b * BONE.size)
            name, parent = _read_name(raw_name), _read_name(raw_parent)
            if not name or name in names or (parent and parent != root_name and parent not in names):
                raise ValueError(f"invalid REMO actor bone hierarchy at {name!r} parent {parent!r}")
            names.append(name)
        tprev = -math.inf
        for f in range(nframes):
            off = frame_off + f * frame_stride
            vals = ROOT_SAMPLE.unpack_from(data, off)
            if not _finite(vals) or vals[0] < tprev:
                raise ValueError("invalid REMO root sample")
            tprev = vals[0]
            if abs(sum(v * v for v in vals[4:8]) - 1.0) > 0.02:
                raise ValueError("invalid REMO root quaternion")
            for b in range(nbones):
                pose = POSE_SAMPLE.unpack_from(data, off + ROOT_SAMPLE.size + b * POSE_SAMPLE.size)
                if not _finite(pose) or abs(sum(v * v for v in pose[3:7]) - 1.0) > 0.02:
                    raise ValueError("invalid REMO bone pose")
        if abs(tprev - end) > 0.002:
            raise ValueError("REMO actor samples do not reach the declared end")
    ranges.sort()
    if any(a[1] > b[0] for a, b in zip(ranges, ranges[1:])):
        raise ValueError("overlapping REMO actor payloads")
    return {"actors": count, "cuts": sorted({ACTOR.unpack_from(data, HEADER.size + i * ACTOR.size)[0]
                                               for i in range(count)}), "bytes": len(data)}


def extract_actor_tracks(path: Path, only_cut: int | None = None,
                         only_root: str | tuple[str, ...] = "c2500_0004", *,
                         world_y_offset: float = ROOT_Y_ORIGIN,
                         model_aliases: dict[str, str] | None = None) -> tuple[list[ActorTrack], dict]:
    from soulstruct.base.animations.sibcam import SIBCAM
    from soulstruct.containers import Binder
    from soulstruct.darksouls1r.maps import MSB
    from soulstruct.havok.fromsoft.darksouls1r.remobnd import RemoAnimationHKX, RemoCut, RemoPartType

    binder = Binder.from_path(path)
    scene = re.match(r'scn(\d{2})(\d{2})\d{2}', path.name)
    if not scene or not math.isfinite(world_y_offset):
        raise ValueError('REMO map identity/origin is invalid')
    area_block = tuple(map(int, scene.groups()))
    msb_path = path.parent.parent / "map" / "MapStudio" / f"m{area_block[0]:02d}_{area_block[1]:02d}_00_00.msb"
    if not msb_path.is_file():
        raise ValueError(f"MSB for REMO entity bindings not found: {msb_path}")
    msb = MSB.from_path(msb_path)
    msb_chars = {p.name: p for p in list(msb.characters) + list(msb.dummy_characters)}
    msb_objects = {p.name: p for p in list(msb.objects) + list(msb.dummy_objects)}
    selected = (only_root,) if isinstance(only_root, str) else only_root
    tracks = []
    skipped_roots = []
    collision_groups = {}
    cut_ids = [only_cut] if only_cut is not None else sorted({int(m.group(1)) for e in binder.entries
               if (m := re.search(r'\\cut(\d{4})\\.*\.sibcam$', e.name, re.IGNORECASE))})
    for cut_id in cut_ids:
        entry = next((e for e in binder.entries if e.name.lower().endswith(f"a{cut_id:04d}.hkx")), None)
        sib_entry = next((e for e in binder.entries if e.name.lower().startswith(f"\\cut{cut_id:04d}\\")
                          and e.name.lower().endswith(".sibcam")), None)
        if entry is None or sib_entry is None:
            raise ValueError(f"REMO cut {cut_id:04d} is missing HKX or SIBCAM")
        hkx = RemoAnimationHKX.from_bytes(entry.data)
        sibcam = SIBCAM.from_bytes(sib_entry.data)
        source_animation = hkx.animation_container.hkx_animation
        frame_duration = float(source_animation.frameDuration)
        frame_count = int(source_animation.numFrames)
        animation_duration = float(source_animation.duration)
        remocut = RemoCut(f"cut{cut_id:04d}", hkx, sibcam)
        all_parts = {part_type: {} for part_type in RemoPartType}
        remocut.load_remo_parts(area_block, all_parts)
        groups = [0, 0, 0, 0]
        for kind, parts in remocut.remo_parts.items():
            if str(kind) != 'h':
                continue
            for part in parts:
                bound = msb.collisions[part.name]
                for i, word in enumerate(bound.display_groups.to_uints()):
                    groups[i] |= int(word)
        collision_groups[cut_id] = groups
        roots = hkx.get_root_bones_by_name()
        for part_type in (RemoPartType.Player, RemoPartType.Character, RemoPartType.Object):
            for part in remocut.remo_parts[part_type]:
                if part.name not in selected:
                    skipped_roots.append({"cut_id": cut_id, "root": part.name,
                                          "reason": f"actor is outside the selected {only_root} runtime slice"})
                    continue
                if part_type is RemoPartType.Player:
                    if part.name != "c0000_0000":
                        skipped_roots.append({"cut_id": cut_id, "root": part.name, "reason": "unsupported player root"})
                        continue
                    msb_part = None
                    model_name = "c0000"
                    entity_id = 0  # explicitly denotes the active player, not a fabricated MSB entity
                elif part_type is RemoPartType.Object:
                    msb_part = msb_objects.get(part.name)
                    if msb_part is None or msb_part.model is None or not (
                            part.name == msb_part.model.name or part.name.startswith(msb_part.model.name + "_")):
                        raise ValueError(f"REMO object {part.name}: exact MSB part/model binding missing")
                    model_name = msb_part.model.name
                    # MSB -1 means no entity ID. Preserve that sentinel in the unsigned DCA
                    # field; identify the object by its exact root name, never a guessed ID.
                    source_id = int(msb_part.entity_id)
                    if source_id < -1:
                        raise ValueError(f'{part.name}: unsupported MSB entity sentinel {source_id}')
                    entity_id = source_id & 0xffffffff
                else:
                    msb_part = msb_chars.get(part.name)
                    if msb_part is None or msb_part.model is None or msb_part.entity_id < -1:
                        skipped_roots.append({"cut_id": cut_id, "root": part.name,
                                              "reason": "no exact matching MSB character/model"})
                        continue
                    model_name = msb_part.model.name
                    if not part.name.startswith(model_name + '_'):
                        raise ValueError(f'{part.name}: exact MSB model binding mismatch')
                    entity_id = int(msb_part.entity_id) & 0xffffffff
                model_name = (model_aliases or {}).get(part.name, model_name)
                root = roots[part.name]
                prefix = part.name + "_"
                parents: dict[str, str] = {}

                def visit(bone, parent_name: str = ""):
                    name = bone.name.removeprefix(prefix)
                    if name in part.cut_arma_frames[remocut.name][0].bone_transforms:
                        parents[name] = parent_name
                        next_parent = name
                    else:
                        next_parent = parent_name
                    for child in bone.children:
                        visit(child, next_parent)

                for child in root.children:
                    visit(child, part.name)
                names = list(parents)
                names.extend(sorted(set(part.cut_arma_frames[remocut.name][0].bone_transforms) - set(names)))
                bones = tuple(ActorBone(n, parents.get(n, "")) for n in names)
                frame_rate = 1.0 / frame_duration if frame_duration else TICK_RATE
                if abs(frame_rate - TICK_RATE) > 0.01:
                    raise ValueError(f"cut {cut_id:04d} animation frame rate {frame_rate} != camera tick rate {TICK_RATE}")
                if frame_count != len(part.cut_arma_frames[remocut.name]) or abs(animation_duration -
                        (sibcam.clip_end_t - sibcam.clip_start_t) / TICK_RATE) > 0.002:
                    raise ValueError("REMO sample count or duration does not match the paired camera interval")
                frame_rows = []
                for index, source_frame in enumerate(part.cut_arma_frames[remocut.name]):
                    root_t = source_frame.root_motion
                    if part_type is RemoPartType.Object and any(abs(float(s)-1.0)>1e-4 for s in root_t.scale):
                        raise ValueError(f'{part.name} cut{cut_id:04d}: non-unit root scale is unsupported; no scale discarded')
                    root_pos = mirror_t(tuple(root_t.translation))
                    root_pos[1] += world_y_offset
                    root_rot = mirror_q([root_t.rotation.x, root_t.rotation.y, root_t.rotation.z, root_t.rotation.w])
                    poses = []
                    for name in names:
                        p = source_frame.bone_transforms[name]
                        pos = mirror_t(tuple(p.translation))
                        quat = mirror_q([p.rotation.x, p.rotation.y, p.rotation.z, p.rotation.w])
                        poses.append(tuple(float(v) for v in (*pos, *quat, *p.scale)))
                    frame_rows.append(ActorFrame(index / TICK_RATE, tuple(map(float, root_pos)),
                                                 tuple(map(float, root_rot)), tuple(poses)))
                tracks.append(ActorTrack(cut_id, entity_id, int(sibcam.clip_start_t),
                                         int(sibcam.clip_end_t), part.name, model_name, bones, tuple(frame_rows)))
    if not tracks:
        raise ValueError(f"REMO binder has no supported root {only_root!r}")
    tracks.sort(key=lambda t: (t.cut_id, t.entity_id, t.root_name))
    return tracks, {"cuts": sorted({t.cut_id for t in tracks}), "entities": [t.entity_id for t in tracks],
                  "roots": [t.root_name for t in tracks], "models": [t.model_name for t in tracks],
                  "samples": [len(t.frames) for t in tracks], "bones": [len(t.bones) for t in tracks],
                  "skipped_roots": skipped_roots,
                  "binding": "0=active Player c0000_0000; 0xffffffff=original unassigned MSB object entity; other IDs from exact MSB part",
                  "world_y_offset": world_y_offset, "map_area_block": area_block,
                  "collision_display_groups": collision_groups,
                  "space": f"root=world; bones=armature/model space; runtime Z mirrored; root Y+{world_y_offset:g}"}


def compact_constant_frames(track: ActorTrack) -> ActorTrack:
    """Lossless removal of interior constant samples at the float32 file precision.

    Keep both ends of a hold. Do not simplify moving poses or guess interpolation tolerances.
    """
    from dataclasses import replace
    def payload(f):
        return struct.pack('<7f', *f.root_position, *f.root_rotation) + b''.join(POSE_SAMPLE.pack(*p) for p in f.poses)
    rows = track.frames
    if len(rows) <= 2:
        return track
    keys = [payload(f) for f in rows]
    kept = [rows[0]] + [rows[i] for i in range(1, len(rows)-1)
                        if keys[i] != keys[i-1] or keys[i] != keys[i+1]] + [rows[-1]]
    return replace(track, frames=tuple(kept))


def export_actor_binder(path: Path, only_cut: int | None = None,
                        only_root: str = "c2500_0004") -> tuple[bytes, dict]:
    tracks, report = extract_actor_tracks(path, only_cut, only_root)
    data = encode_tracks(tracks)
    report['validation'] = validate_tracks(data)
    return data, report


REMO_OBJECT_ROOTS = ('o0500_0000', 'o8540_0001', 'o8540_0002', 'o8540_0003', 'o8549_0000')


def _write_object_tracks(tracks: list[ActorTrack], out: Path) -> dict:
    out.mkdir(parents=True, exist_ok=True)
    files = {}
    for root in REMO_OBJECT_ROOTS:
        selected = [compact_constant_frames(t) for t in tracks if t.root_name == root]
        if not selected:
            raise ValueError(f'missing required original object root {root}')
        data = encode_tracks(selected, version=OBJECT_VERSION)
        filename = f'cutscene_180101_{root}.dca'
        (out / filename).write_bytes(data)
        files[filename] = dict(bytes=len(data), source_samples=[len(t.frames) for t in tracks if t.root_name == root],
                               samples=[len(t.frames) for t in selected], validation=validate_tracks(data))
    return files


def export_object_tracks(path: Path, out: Path) -> dict:
    """One original DCA companion per exact root, decoded together without runtime HKX."""
    tracks, report = extract_actor_tracks(path, only_root=REMO_OBJECT_ROOTS)
    report['files'] = _write_object_tracks(tracks, out)
    return report


def export_supported_opening(path: Path, out: Path) -> dict:
    """Reproduce the accepted camera/actor/audio assets plus the supported source objects."""
    from .cutscene_camera import export_camera_binder
    from .cutscene_audio import export_cues
    actors = {'c2500_0004': 'cutscene_180101.dca',
              'c2500_0000': 'cutscene_180101_0010_c2500_0000.dca',
              'c2500_0006': 'cutscene_180101_0010_c2500_0006.dca',
              'c2500_0007': 'cutscene_180101_0010_c2500_0007.dca',
              'c0000_0000': 'cutscene_180101_player.dca', 'c0000_0003': 'cutscene_180101_c0000_0003.dca'}
    tracks, report = extract_actor_tracks(path, only_root=tuple(actors) + REMO_OBJECT_ROOTS)
    report['files'] = _write_object_tracks(tracks, out)
    for root, filename in actors.items():
        selected = [t for t in tracks if t.root_name == root]
        data = encode_tracks(selected)
        (out / filename).write_bytes(data)
        report['files'][filename] = dict(bytes=len(data), validation=validate_tracks(data))
    camera, report['camera'] = export_camera_binder(path)
    (out / 'cutscene_180101.dcc').write_bytes(camera)
    audio, report['audio'] = export_cues(path)
    (out / 'cutscene_180101.dcs').write_bytes(audio)
    return report


if __name__ == '__main__':
    import argparse
    import json
    ap = argparse.ArgumentParser(description='Export verified REMO object tracks to DCA companions')
    ap.add_argument('--game-dir', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--complete', action='store_true', help='also export the existing camera, character and sound companions')
    args = ap.parse_args()
    export = export_supported_opening if args.complete else export_object_tracks
    report = export(args.game_dir / 'remo/scn180101.remobnd.dcx', args.out)
    (args.out / 'cutscene_180101_objects.json').write_text(json.dumps(report, indent=2) + '\n')
