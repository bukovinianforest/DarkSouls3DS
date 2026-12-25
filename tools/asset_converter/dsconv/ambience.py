"""Ambience of a map (maps/<map>/ambience.dsb, dsm_format.h "DSE1"): the MSB's ambient sound events
(sound type 0, a region each) and the looping waveforms they play, streamed from the SD card.

An MSB sound event names an FMOD event ("a" + 9 digits) and a region (point, sphere or box; a box's
origin is the centre of its bottom face). Its waveform (the event's first definition, its heaviest
variant) is usually a long stereo loop in the map's stream bank (frpg_sm18.fsb: 97 s for the asylum's
wind and damp rooms). Streams are DSP-ADPCM per channel at sound.SAMPLE_RATE, stored in blocks of
BLOCK_FRAMES frames (channel 0's frames, then channel 1's), with each channel's decoder context
(predictor/scale, history) at every block start, so playback can start or loop at any block without
decoding from the beginning. The metadata is small; the block data follows it in the file and is
read while playing.

Sound events of type 3 (Darkroot's insects, birds and frogs, KB 219) are looping places too, with
short waves and the prefix "o": they stand in a section of their own and play from sounds.dsb.
"""
from __future__ import annotations

import hashlib
import struct
from pathlib import Path

import numpy as np

from . import coords
from . import formats as F
from . import sound as SD

TYPE_STREAM, TYPE_PLACE = 0, 3  # MSB sound types; 6 is music, which the game's scripts start
MAX_PLACES = 256             # audio/sound_places.h
BLOCK_FRAMES = 1024          # 14 336 samples (0.65 s at 22 050 Hz), 8 KiB per channel
SHAPE_POINT, SHAPE_SPHERE, SHAPE_BOX = 0, 1, 2


def emitter_geometry(region) -> tuple[int, np.ndarray, np.ndarray, np.ndarray]:
    """(shape, runtime centre, half extents or radius, runtime 3x3 rotation) of an MSB region."""
    shape = getattr(region, "shape", None)
    kind = type(shape).__name__ if shape is not None else "PointShape"
    lin, t = coords.msb_matrix(region.translate, region.rotate)
    mirror = np.diag([1.0, 1.0, -1.0])
    rot = mirror @ lin @ mirror
    if kind == "SphereShape":
        return SHAPE_SPHERE, coords.game_point_to_runtime(t), np.array([float(shape.radius), 0, 0]), rot
    if kind == "BoxShape":
        half = np.array([float(shape.width), float(shape.height), float(shape.depth)]) / 2.0
        centre = (lin @ np.array([0.0, half[1], 0.0]) + t) * coords.MIRROR
        return SHAPE_BOX, centre, half, rot
    return SHAPE_POINT, coords.game_point_to_runtime(t), np.zeros(3), rot


def encode_stream(pcm: np.ndarray, cache: Path | None, coefficients=None) -> tuple[list[np.ndarray], list[bytes], list[list[int]]]:
    """Per channel: coefficients, ADPCM bytes, decoded samples (for the block contexts)."""
    key = hashlib.blake2b(pcm.tobytes() + f"{BLOCK_FRAMES}|stream-v1".encode(), digest_size=12).hexdigest()
    if coefficients is not None:
        key = hashlib.blake2b(key.encode() + np.asarray(coefficients, np.int16).tobytes(), digest_size=12).hexdigest()
    path = cache / f"{key}.npz" if cache else None
    if path is not None and path.exists():
        z = np.load(path)
        ch = int(z["channels"])
        return ([z[f"coefs{c}"] for c in range(ch)], [z[f"adpcm{c}"].tobytes() for c in range(ch)],
                [z[f"recon{c}"].tolist() for c in range(ch)])
    coefs, data, recon = [], [], []
    for c in range(pcm.shape[1]):
        rec: list[int] = []
        cf, ad = SD.dsp_encode(pcm[:, c], candidates=3, reconstruction=rec,
                               coefficients=None if coefficients is None else coefficients[c])
        coefs.append(cf)
        data.append(ad)
        recon.append(rec)
    if path is not None:
        path.parent.mkdir(parents=True, exist_ok=True)
        arrays = {"channels": np.int64(len(coefs))}
        for c in range(len(coefs)):
            arrays[f"coefs{c}"] = coefs[c]
            arrays[f"adpcm{c}"] = np.frombuffer(data[c], np.uint8)
            arrays[f"recon{c}"] = np.asarray(recon[c], np.int16)
        np.savez(path, **arrays)
    return coefs, data, recon


def to_rate(pcm: np.ndarray, rate: int) -> np.ndarray:
    """float (frames, channels) -> int16 (frames, channels) at sound.SAMPLE_RATE, at most 2 channels."""
    chans = [SD.to_mono_rate(pcm[:, c:c + 1], rate) for c in range(min(2, pcm.shape[1]))]
    n = min(len(c) for c in chans)
    return np.stack([c[:n] for c in chans], 1)


def place(ev, region, project: SD.FevProject, fe: SD.FevEvent) -> tuple:
    """AMBIENT_PLACE of a type 3 sound event. The game stops the sound at the event's stop distance; the definition's volume
    comes on top of the event's, which the bank holds."""
    shape, centre, half, _rot = emitter_geometry(region)
    if shape == SHAPE_BOX:
        raise ValueError(f"{ev.name}: a looping place is a point or a sphere")
    volumes = [project.volumes[d] for d in fe.defs] if project.volumes else [1.0]
    return (int(ev.sound_id), int(ev.entity_id or -1), *centre, half[0], min(fe.stop_distance, fe.max_distance),
            sum(volumes) / len(volumes))


def build_ambience(msb, sound_dir: Path, fev_names: list[str], out_path: Path, cache_dir: Path | None = None,
                   scripted: bool = False) -> dict:
    """`scripted`: also the looping places and which entity each emitter is, for a map whose event script runs."""
    projects = [(n, SD.read_fev((sound_dir / f"{n}.fev").read_bytes())) for n in fev_names
                if (sound_dir / f"{n}.fev").exists()]
    banks: dict[str, list[SD.FsbSample]] = {}
    streams: dict[tuple[str, int], int] = {}
    stream_src: list[SD.FsbSample] = []
    emitters, missing, entities, places = [], [], [], []
    for ev in msb.sounds:
        kind = int(ev.sound_type)
        if kind != TYPE_STREAM and not (scripted and kind == TYPE_PLACE):
            continue
        name = f"{SD.PREFIX[kind]}{int(ev.sound_id):09d}"
        found = next(((pn, pr, pr.events[name]) for pn, pr in projects if name in pr.events), None)
        region = getattr(ev, "base_region", None) or getattr(ev, "attached_region", None)
        if found is None or region is None or not found[2].defs:
            missing.append(name if found is None else f"{name}: no region or definition")
            continue
        _pn, pr, fe = found
        waves = pr.defs[fe.defs[0]][1]
        if not waves:
            missing.append(f"{name}: no waveform")
            continue
        if kind == TYPE_PLACE:
            places.append(place(ev, region, pr, fe))
            continue
        w = max(waves, key=lambda x: x.weight)
        if w.bank not in banks:
            p = sound_dir / f"{w.bank}.fsb"
            banks[w.bank] = SD.read_fsb4(p.read_bytes()) if p.exists() else []
        if w.index >= len(banks[w.bank]):
            missing.append(f"{name}: {w.bank}:{w.index} not in the bank")
            continue
        key = (w.bank, w.index)
        if key not in streams:
            streams[key] = len(stream_src)
            stream_src.append(banks[w.bank][w.index])
        shape, centre, half, rot = emitter_geometry(region)
        emitters.append((int(ev.sound_id), streams[key], shape, centre, half, rot, fe.volume, fe.min_distance,
                         fe.max_distance, ev.name))
        entities.append(int(ev.entity_id or -1))
    encoded = []
    for s in stream_src:
        pcm = to_rate(SD.decode_sample(s), s.freq)
        encoded.append((s.name, len(pcm), encode_stream(pcm, cache_dir)))
    if len(places) > MAX_PLACES:
        raise ValueError(f"{len(places)} looping places, the runtime takes {MAX_PLACES}")
    report = write_streams(out_path, emitters, encoded, entities if scripted and max(entities, default=0) > 0 else (), places)
    report["missing"] = missing
    report["places"] = len(places)
    report["place_sounds"] = sorted({p[0] for p in places})
    return report


def emitters_with_sound(path: Path, sound_id: int) -> list[int]:
    """Indices of the emitters of an ambience.dsb whose MSB sound id is sound_id."""
    c = F.read_container(Path(path).read_bytes(), F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)
    return [i for i, e in enumerate(c.section("AEMT", F.AMBIENT_EMITTER)) if int(e[0]) == int(sound_id)]


def stored_name(name: str) -> str:
    """An MSB event name as AmbientEmitter.name stores it (ASCII with '?', 15 bytes plus NUL)."""
    return F.fixed_str(name, 16).rstrip(b"\0").decode("ascii")


def emitters_named(path: Path, sound_id: int, name: str) -> list[int]:
    """Indices of the emitters of an ambience.dsb with this sound id and this stored name."""
    c = F.read_container(Path(path).read_bytes(), F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)
    return [i for i, e in enumerate(c.section("AEMT", F.AMBIENT_EMITTER))
            if int(e[0]) == int(sound_id) and bytes(e[-1]).rstrip(b"\0").decode("ascii") == name]


def write_streams(out_path: Path, emitters, encoded, entities=(), places=()) -> dict:
    """Shared DSE1 packer; encoded entries are (name, PCM sample count, DSP channel data). `entities` (per emitter) and
    `places` (AMBIENT_PLACE rows) are optional sections."""
    recs, blobs, contexts = [], [], []
    for name, n, (coefs, data, recon) in encoded:
        ch = len(data)
        frames = (n + 13) // 14
        nblocks = (frames + BLOCK_FRAMES - 1) // BLOCK_FRAMES
        first_ctx = len(contexts)
        out = bytearray()
        for b in range(nblocks):
            f0, f1 = b * BLOCK_FRAMES, min(frames, (b + 1) * BLOCK_FRAMES)
            for c in range(ch):
                h1 = recon[c][f0 * 14 - 1] if f0 else 0
                h2 = recon[c][f0 * 14 - 2] if f0 else 0
                contexts.append((data[c][f0 * 8], h1, h2))
                out += data[c][f0 * 8:f1 * 8]
        blobs.append(bytes(out))
        recs.append([0, len(out), n, nblocks, ch, SD.SAMPLE_RATE, 0, first_ctx, [coefs[c] for c in range(ch)], name])
    # write: metadata sections, then the block data (not covered by the metadata CRC); the stream
    # table holds absolute file offsets, known once the layout is
    w = F.ContainerWriter(F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)
    w.add_section("AINF", F.AMBIENCE_INFO.pack(len(emitters), len(recs), BLOCK_FRAMES, SD.SAMPLE_RATE, len(contexts),
                                               0, 0, 0), 1)
    w.add_section("AEMT", b"".join(F.AMBIENT_EMITTER.pack(sid, st, shape, 0, *centre, *half, *rot.reshape(-1), vol, mind, maxd,
                                                          F.fixed_str(nm, 16))
                                   for sid, st, shape, centre, half, rot, vol, mind, maxd, nm in emitters), len(emitters))
    def stream_table():
        return b"".join(F.AMBIENT_STREAM.pack(off, size, n, nb, ch, rate, loop, first, *[int(v) for v in coefs[0]],
                                              *[int(v) for v in (coefs[1] if ch > 1 else coefs[0])], F.fixed_str(nm, 24), 0)
                        for off, size, n, nb, ch, rate, loop, first, coefs, nm in recs)
    w.add_section("ASTR", stream_table(), len(recs))
    w.add_section("ACTX", b"".join(F.AMBIENT_CONTEXT.pack(ps, h1, h2, 0) for ps, h1, h2 in contexts), len(contexts))
    if len(entities):
        w.add_section("AENT", struct.pack(f"<{len(entities)}i", *entities), len(entities))
    if len(places):
        w.add_section("APLC", b"".join(F.AMBIENT_PLACE.pack(*p) for p in places), len(places))
    for b in blobs:
        w.add_blob(b)
    _, _, blob_offsets, _ = w.layout()
    for r, off in zip(recs, blob_offsets):
        r[0] = off
    next(s for s in w.sections if s.tag == "ASTR").payload = stream_table()
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(w.build())
    return {"emitters": len(emitters), "streams": len(recs), "seconds": round(sum(r[2] for r in recs) / SD.SAMPLE_RATE, 1),
            "data_bytes": sum(len(b) for b in blobs), "missing": [],
            "stream_names": [r[9] for r in recs]}
