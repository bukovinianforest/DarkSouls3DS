"""Sound bank of a map: the sounds its characters' and objects' animations play, for the 3DS DSP.

Chain in the game files:
- TAE event 128 (PlaySound) carries (sound type, sound id) in its first two int32 parameters.
- The type gives the FMOD event name prefix: c (character), o (object), s (effect), a (ambience), ...
  Two types depend on a material: 8 (floor) normally picks event id + floor material - 1,
  and 9 (armor) picks event id + the armor's defenseMaterial, under the c prefix.
  Family-base and already-concrete IDs use the documented port fallbacks in _event_names;
  these are not a claim of complete native FMOD routing semantics.
- FMOD Designer event files (sound/frpg_*.fev, "FEV1") list the events and the sound definitions;
  an event's layers name the definitions it plays (a definition's variants are picked at random by
  weight), a definition lists its waveforms: file name, sample bank and index.
- The sample banks (sound/frpg_*.fsb, "FSB4") hold the waveforms as MPEG-1 Layer III, each frame
  zero-padded to 4 bytes.

Output (maps/<map>/sounds.dsb, dsm_format.h "DSS1"): events keyed by (type, id, material), weighted
variants, and mono DSP-ADPCM samples (the DSP decodes them; 8 bytes per 14 samples) at SAMPLE_RATE.
"""
from __future__ import annotations

import hashlib
import io
import re
import struct
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from . import formats as F

SAMPLE_RATE = 22050
MAX_SECONDS = 6.0          # longer waveforms are streamed sounds (ambience, music): not in this bank
LONG_SECONDS = 13.0        # ... of a streamed bank, which holds only what plays: gates, lifts, a giant's death cry
PREFIX = {0: "a", 1: "c", 3: "o", 4: "p", 5: "s", 8: "c", 9: "c"}  # sound types this bank resolves
TYPE_FLOOR, TYPE_ARMOR = 8, 9
ANY_MATERIAL = 0xFFFF
TAE_SOUND_SIZES = {128: 8, 129: 16, 130: 16}
# o6100's converted Firelink TAE requests this exact object event. The playable
# original definition (o6200start.wav) lives in frpg_m16, not frpg_m10/main.
# Resolve only a requested source event; ordinary project precedence stays first.
EVENT_BANK_FALLBACKS = {(3, 610000001): "frpg_m16"}


# ------------------------------------------------------------------------------------------------
# FSB4 sample banks

@dataclass
class FsbSample:
    name: str
    length: int        # PCM samples per channel
    freq: int
    channels: int
    mode: int
    data: bytes
    loop_start: int = 0
    loop_end: int = 0  # inclusive source PCM sample, before resampling


# Layer III bitrates (kbit/s) for MPEG-1 and MPEG-2 / 2.5; sample rates by version bits (3, 2, 0)
_MPEG_BITRATES = {1: (0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0),
                  2: (0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0)}
_MPEG_RATES = {3: (44100, 48000, 32000), 2: (22050, 24000, 16000), 0: (11025, 12000, 8000)}


def read_fsb4(data: bytes) -> list[FsbSample]:
    magic, count, header_size, data_size, _version, mode = struct.unpack_from("<4sIIIII", data, 0)
    if magic != b"FSB4":
        raise ValueError("not an FSB4 bank")
    if 0x30 + header_size + data_size > len(data):
        raise ValueError("FSB4 bank truncated")
    off, pos, samples = 0x30, 0x30 + header_size, []
    first = None
    for i in range(count):
        if i == 0 or not (mode & 2):  # 2: basic headers after the first
            size, raw_name = struct.unpack_from("<H30s", data, off)
            length, csize, loop_start, loop_end, smode, freq, _v, _p, _pr, ch = struct.unpack_from("<IIIIIIhhhH", data, off + 32)
            off += size
            first = (smode, freq, ch)
            name = raw_name.split(b"\0")[0].decode("latin-1")
        else:
            length, csize = struct.unpack_from("<II", data, off)
            off += 8
            smode, freq, ch = first
            name = f"#{i}"
            loop_start, loop_end = 0, length - 1
        samples.append(FsbSample(name, length, freq, ch, smode, data[pos:pos + csize], loop_start, loop_end))
        pos += csize
    return samples


def unpad_mpeg(data: bytes) -> bytes:
    """The MPEG frames of an FSB4 sample without the zero padding FMOD puts after each frame."""
    out, off = bytearray(), 0
    while off + 4 <= len(data):
        h = struct.unpack_from(">I", data, off)[0]
        version, rate_i = (h >> 19) & 3, (h >> 10) & 3
        if (h >> 21) & 0x7FF != 0x7FF or version == 1 or (h >> 17) & 3 != 1 or rate_i == 3:
            off += 1  # padding (or the dead stub at the end)
            continue
        br = _MPEG_BITRATES[1 if version == 3 else 2][(h >> 12) & 15]
        if br == 0:
            off += 1
            continue
        sr = _MPEG_RATES[version][rate_i]
        size = (144000 if version == 3 else 72000) * br // sr + ((h >> 9) & 1)
        if off + size > len(data):
            break
        out += data[off:off + size]
        off += size
    return bytes(out)


def decode_sample(s: FsbSample) -> np.ndarray:
    """PCM as float32 in [-1, 1], shape (frames, channels), trimmed to the header's length."""
    if s.mode & 0x10 and not s.mode & 0x200:  # 16-bit PCM as it stands (scene 120110), not MPEG
        n = len(s.data) // (2 * s.channels)
        pcm = np.frombuffer(s.data, "<i2", n * s.channels).reshape(n, s.channels).astype(np.float32) / 32768.0
    else:
        import soundfile as sf
        pcm, _rate = sf.read(io.BytesIO(unpad_mpeg(s.data)), dtype="float32", always_2d=True)
    return pcm[:s.length] if len(pcm) >= s.length else np.pad(pcm, ((0, s.length - len(pcm)), (0, 0)))


def to_mono_rate(pcm: np.ndarray, rate: int, target: int = SAMPLE_RATE) -> np.ndarray:
    from math import gcd
    from scipy.signal import resample_poly
    mono = pcm.mean(axis=1) if pcm.ndim == 2 else pcm
    if rate != target:
        g = gcd(rate, target)
        mono = resample_poly(mono, target // g, rate // g)
    return np.clip(np.rint(mono * 32767.0), -32768, 32767).astype(np.int16)


# ------------------------------------------------------------------------------------------------
# FEV1 event files

@dataclass
class FevWave:
    file: str
    bank: str
    index: int
    weight: int


@dataclass
class FevEvent:
    name: str
    volume: float
    min_distance: float
    max_distance: float
    defs: list[int] = field(default_factory=list)
    stop_distance: float = 200.0            # user property; the game's own default (KB 219)


@dataclass
class FevProject:
    events: dict[str, FevEvent]
    defs: list[tuple[str, list[FevWave]]]   # (name, wavetable variants)
    volumes: list[float] = field(default_factory=list)  # per definition; empty: not found in the file


def _lenstr(b: bytes, off: int) -> tuple[str, int]:
    n = struct.unpack_from("<I", b, off)[0]
    if n == 0 or n > 512 or off + 4 + n > len(b) or b[off + 3 + n] != 0:
        raise ValueError(f"bad string at {off:#x}")
    return b[off + 4:off + 3 + n].decode("latin-1"), off + 4 + n


_EVENT_NAME = re.compile(rb"\x0b\x00\x00\x00([a-z][0-9]{9})\x00")
_LAYER = re.compile(rb"[\x00-\x0f]\x00\xff\xff\x00\x00([\x01-\x10])\x00")


_STOP_DISTANCE = re.compile(rb"stopDistance\x00\x01\x00\x00\x00", re.IGNORECASE)  # its type: a float follows
_DEFINITION = re.compile(rb"/[A-Za-z0-9_]+/[^\x00/]+\x00")


def _definitions(data: bytes, off: int) -> tuple[list[tuple[str, list[FevWave]]], list[int]]:
    """The definition list at `off`: its count, then (name, property index, wave count, waves). And the property indices."""
    count = struct.unpack_from("<I", data, off)[0]
    if not 0 < count < 65536:
        raise ValueError(f"no definition list at {off:#x}")
    off += 4
    defs: list[tuple[str, list[FevWave]]] = []
    properties: list[int] = []
    for _ in range(count):
        name, off = _lenstr(data, off)
        prop, nwaves = struct.unpack_from("<II", data, off)
        properties.append(prop)
        off += 8
        waves = []
        for _w in range(nwaves):
            wtype, weight = struct.unpack_from("<II", data, off)
            if wtype != 0:
                raise ValueError(f"definition {name}: waveform type {wtype} (only wavetables are read)")
            file, off = _lenstr(data, off + 8)
            bank, off = _lenstr(data, off)
            index, _length_ms = struct.unpack_from("<II", data, off)
            off += 8
            waves.append(FevWave(file, bank, index, weight))
        defs.append((name.split("/")[-1], waves))
    return defs, properties


def _definition_volumes(data: bytes, end: int, properties: list[int]) -> list[float]:
    """The property table ends where the definition list begins (`end`): a count and 64 bytes each, which begin with the play
    mode, the spawn times and count, then the volume (KB 219). Empty when there is no such table."""
    count = max(properties) + 1
    first = end - 64 * count
    if first < 4 or struct.unpack_from("<I", data, first - 4)[0] != count:
        return []
    table = [struct.unpack_from("<f", data, first + 64 * i + 16)[0] for i in range(count)]
    return [table[i] for i in properties] if all(0.0 <= v <= 1.0 for v in table) else []


def read_fev(data: bytes) -> FevProject:
    """Events (name, volume, 3D distances, the definitions their layers play) and the sound
    definitions with their wavetable variants. The definition list is parsed field by field; events
    are found by name and their layers by the layer header (flags, priority -1, parameter 0, sound
    count), which every event of the Remastered files uses."""
    if data[:4] != b"FEV1":
        raise ValueError("not an FEV1 file")
    _lenstr(data, 16)
    # The definition list: count, then the definitions. Their names are paths ("/<folder>/<name>"); the folder is usually the
    # project's name, but a list may begin with another project's sound, so the first path that opens a whole list counts.
    defs: list[tuple[str, list[FevWave]]] = []
    volumes: list[float] = []
    first_def = len(data)
    error = None
    for m in _DEFINITION.finditer(data):
        try:
            defs, properties = _definitions(data, m.start() - 8)
        except (ValueError, struct.error) as problem:
            error = error or problem
            continue
        first_def = m.start() - 4
        volumes = _definition_volumes(data, m.start() - 8, properties)
        break
    else:
        if error:
            raise error
    events: dict[str, FevEvent] = {}
    found = [(mm.start(1), mm.group(1).decode()) for mm in _EVENT_NAME.finditer(data, 0, first_def)]
    for k, (o, name) in enumerate(found):
        end = found[k + 1][0] - 4 if k + 1 < len(found) else first_def
        base = o + len(name) + 1           # the event's GUID, then its properties
        guid_end = base + 16
        volume, = struct.unpack_from("<f", data, guid_end)
        max_d, min_d = struct.unpack_from("<ff", data, base + 0x34)  # 3D max / min distance
        ev = FevEvent(name, volume, min_d, max_d)
        for lm in _LAYER.finditer(data, guid_end, end):
            _flags, index = struct.unpack_from("<HH", data, lm.end())
            if index < len(defs) and index not in ev.defs:
                ev.defs.append(index)
        if not ev.defs:  # simple events keep a definition of their own name
            ev.defs = [i for i, (dn, _) in enumerate(defs) if dn == name]
        stop = _STOP_DISTANCE.search(data, guid_end, end)
        if stop:
            ev.stop_distance, = struct.unpack_from("<f", data, stop.end())
        events[name] = ev
    return FevProject(events, defs, volumes)


# ------------------------------------------------------------------------------------------------
# DSP-ADPCM (the 3DS / GameCube format: 8-byte frames of 14 samples, 8 predictor pairs per sample)

def _choose_coefs(x: np.ndarray, n_coefs: int = 8) -> np.ndarray:
    """Eight second-order predictors (float pairs) fitted to the signal: least squares per 14-sample
    frame, then energy-weighted k-means."""
    nf = max(1, (len(x) + 13) // 14)
    xp = np.zeros(nf * 14 + 2)
    xp[2:2 + len(x)] = x
    y, h1, h2 = xp[2:].reshape(nf, 14), xp[1:-1].reshape(nf, 14), xp[:-2].reshape(nf, 14)
    a11, a12, a22 = (h1 * h1).sum(1), (h1 * h2).sum(1), (h2 * h2).sum(1)
    b1, b2 = (y * h1).sum(1), (y * h2).sum(1)
    det = a11 * a22 - a12 * a12
    ok = det > 1e-3 * (a11 * a22 + 1e-9)
    c1 = np.where(ok, (b1 * a22 - b2 * a12) / np.where(ok, det, 1), 0.0)
    c2 = np.where(ok, (b2 * a11 - b1 * a12) / np.where(ok, det, 1), 0.0)
    pts = np.clip(np.stack([c1, c2], 1), -3.9, 3.9)
    w = (y * y).sum(1) + 1.0
    # seeds: fixed common predictors, refined by weighted k-means on the frames
    centers = np.array([[0, 0], [1, 0], [2, -1], [1.8, -0.82], [1.5, -0.5], [0.9, 0], [1.95, -0.96], [1.2, -0.3]],
                       dtype=np.float64)[:n_coefs]
    for _ in range(12):
        d = ((pts[:, None, :] - centers[None]) ** 2).sum(2)
        lab = d.argmin(1)
        for k in range(n_coefs):
            sel = lab == k
            if sel.any():
                centers[k] = (pts[sel] * w[sel, None]).sum(0) / w[sel].sum()
    centers[0] = (0.0, 0.0)  # keep one silent/transient predictor
    return centers


def dsp_encode(pcm: np.ndarray, candidates: int = 8, reconstruction: list | None = None,
               coefficients: np.ndarray | None = None) -> tuple[np.ndarray, bytes]:
    """int16 PCM -> (16 int16 coefficients, ADPCM bytes). The first frame's header byte is the
    initial predictor/scale; both history samples start at 0. `candidates` limits the exact search to
    the predictors with the smallest ideal error per frame (streams use 3: four times faster, about
    0.3 dB worse); `reconstruction`, if given, receives the decoded samples (the DSP's output)."""
    x = pcm.astype(np.int64)
    if coefficients is None:
        coefs_f = _choose_coefs(x.astype(np.float64))
        coefs = np.clip(np.rint(coefs_f * 2048), -32768, 32767).astype(np.int64)
    else:
        coefs = np.asarray(coefficients)
        if coefs.size != 16 or not np.isfinite(coefs).all() or (coefs < -32768).any() or (coefs > 32767).any():
            raise ValueError("invalid shared DSP coefficients")
        coefs = coefs.astype(np.int64).reshape(8, 2)
    nf = max(1, (len(x) + 13) // 14)
    xs = np.zeros(nf * 14, np.int64)
    xs[:len(x)] = x
    # per frame and predictor, the scale that covers the ideal residual (vectorised); then the exact
    # quantisation of every predictor with that scale and its neighbours, keeping the smallest error
    xp = np.concatenate([[0, 0], xs]).astype(np.float64)
    y, h1, h2 = xp[2:].reshape(nf, 14), xp[1:-1].reshape(nf, 14), xp[:-2].reshape(nf, 14)
    err = y[:, None, :] - (coefs[None, :, 0, None] * h1[:, None, :] + coefs[None, :, 1, None] * h2[:, None, :]) / 2048.0
    peak = np.abs(err).max(2)                                   # (frames, predictors)
    order = np.argsort((err ** 2).sum(2), axis=1)[:, :max(1, min(8, candidates))].tolist()
    scale0 = np.zeros(peak.shape, np.int64)
    for sc in range(12):
        scale0 = np.where(peak > 7 * (1 << sc), sc + 1, scale0)
    scale0 = np.minimum(scale0, 12).tolist()
    out = bytearray(nf * 8)
    hist1 = hist2 = 0
    cf = coefs.tolist()
    xl = xs.tolist()
    for f in range(nf):
        frame = xl[f * 14:(f + 1) * 14]
        best = None
        for ci in order[f]:
            c1, c2 = cf[ci]
            s0 = scale0[f][ci]
            for sc in (s0 - 1, s0, s0 + 1):
                if sc < 0 or sc > 12:
                    continue
                step = 1 << sc
                a, b, e2, nibs, rec = hist1, hist2, 0, [], []
                for v0 in frame:
                    pred = c1 * a + c2 * b
                    nib = int(round((v0 * 2048 - pred) / (2048.0 * step)))
                    nib = -8 if nib < -8 else (7 if nib > 7 else nib)
                    v = ((nib * step) * 2048 + pred + 1024) >> 11
                    v = -32768 if v < -32768 else (32767 if v > 32767 else v)
                    e2 += (v - v0) * (v - v0)
                    b, a = a, v
                    nibs.append(nib)
                    rec.append(v)
                if best is None or e2 < best[0]:
                    best = (e2, ci, sc, nibs, a, b, rec)
        _, ci, sc, nibs, hist1, hist2, rec = best
        if reconstruction is not None:
            reconstruction.extend(rec)
        out[f * 8] = (ci << 4) | sc
        for i, nib in enumerate(nibs):
            out[f * 8 + 1 + i // 2] |= (nib & 15) << (4 if i % 2 == 0 else 0)
    return coefs.astype(np.int16).ravel(), bytes(out)


def dsp_decode(coefs: np.ndarray, data: bytes, n: int, hist1: int = 0, hist2: int = 0) -> np.ndarray:
    c = np.asarray(coefs, np.int64).reshape(8, 2).tolist()
    out = []
    for f in range(len(data) // 8):
        hdr = data[f * 8]
        c1, c2 = c[hdr >> 4]
        step = 1 << (hdr & 15)
        for i in range(14):
            byte = data[f * 8 + 1 + i // 2]
            nib = (byte >> 4) if i % 2 == 0 else (byte & 15)
            nib = nib - 16 if nib >= 8 else nib
            v = ((nib * step) * 2048 + c1 * hist1 + c2 * hist2 + 1024) >> 11
            v = -32768 if v < -32768 else (32767 if v > 32767 else v)
            hist2, hist1 = hist1, v
            out.append(v)
    return np.array(out[:n], np.int16)


# ------------------------------------------------------------------------------------------------
# Bank

@dataclass
class BankEvent:
    type: int
    material: int
    id: int
    volume: float
    min_distance: float
    max_distance: float
    samples: list[tuple[int, int]]  # (sample index, weight)
    fev_name: str = ""


def floor_material(hkx_material: int) -> int:
    return int(hkx_material) % 100


def _event_names(stype: int, sid: int, floor_mats, armor_mat: int) -> list[tuple[int, str]]:
    """(material key, FEV event name) candidates for a TAE sound."""
    p = PREFIX.get(stype)
    if p is None:
        return []
    if stype == TYPE_FLOOR:
        names = [(m, f"{p}{sid - 1 + m:09d}") for m in sorted(floor_mats) if m >= 1]
        names += [(ANY_MATERIAL, f"{p}{sid:09d}")]
        # Some source clips request 1000/3000, while the corresponding stone
        # entries are 1001/3001. Only when ordinary routing has no playable
        # definition, fall back to that source family (port policy). Preserve
        # all already-playable material bindings and their source gains.
        if sid > 0 and sid % 1000 == 0:
            names += [(m, f"{p}{sid + m:09d}") for m in sorted(floor_mats) if m >= 1]
            names += [(ANY_MATERIAL, f"{p}{sid + 1:09d}")]
        return names
    if stype == TYPE_ARMOR:
        names = [(ANY_MATERIAL, f"{p}{sid + armor_mat:09d}")] if armor_mat > 0 else []
        # Prefer the material-specific event. A few clips already carry the
        # concrete source event ID (e.g. body-armor-rolling); use it only when
        # the material-specific event has no playable source definition.
        literal = (ANY_MATERIAL, f"{p}{sid:09d}")
        return names + ([literal] if literal not in names else [])
    return [(ANY_MATERIAL, f"{p}{sid:09d}")]


def build_sound_bank(sound_dir: Path, fev_names: list[str], tae_sounds: set[tuple[int, int]], floor_mats: set[int],
                     armor_mat: int, out_path: Path, cache_dir: Path | None = None,
                     max_seconds: float = MAX_SECONDS,
                     explicit_names: dict[tuple[int, int], str] | None = None,
                     sample_rate: int = SAMPLE_RATE, streamed: bool = False, keep: set[tuple[int, int]] = frozenset(),
                     keep_bytes: int = 0) -> dict:
    """Resolve the TAE sounds through the FEV files (first playable match in project order), encode the
    waveforms they need at `sample_rate` and write the bank. Returns report statistics.
    `streamed`: the runtime reads the samples while playing; it reads the heaviest variant of the `keep`
    sounds ahead, the shortest first, up to `keep_bytes` in all."""
    projects = []
    fallbacks = sorted({EVENT_BANK_FALLBACKS[key] for key in tae_sounds if key in EVENT_BANK_FALLBACKS})
    for name in dict.fromkeys([*fev_names, *fallbacks]):
        p = sound_dir / f"{name}.fev"
        if p.exists():
            projects.append((name, read_fev(p.read_bytes())))
    events: list[BankEvent] = []
    missing, skipped_long, literal_armor = [], [], []
    wave_index: dict[tuple[str, int], int] = {}
    wave_list: list[tuple[str, int, str]] = []
    for stype, sid in sorted(tae_sounds):
        # UI FEV events have original names but no TAE sound-type record. A caller may supply
        # an explicit pack-local namespace (e.g. ASCII 'f') instead of inventing a TAE type.
        explicit = explicit_names.get((stype, sid)) if explicit_names else None
        if explicit is not None and not re.fullmatch(r"[a-z][0-9]{9}", explicit):
            raise ValueError(f"invalid explicit FEV name: {explicit!r}")
        cands = [(ANY_MATERIAL, explicit)] if explicit else _event_names(stype, sid, floor_mats, armor_mat)
        if not cands:
            missing.append((stype, sid, "type not resolved"))
            continue
        hit_any = False
        resolved_materials = set()
        for mat, ev_name in cands:
            if mat in resolved_materials:
                continue  # Alternatives, never two rows with an identical bank key.
            proj_ev = next(((pn, pr, pr.events[ev_name]) for pn, pr in projects
                            if ev_name in pr.events and any(pr.defs[d][1] for d in pr.events[ev_name].defs)), None)
            if proj_ev is None:
                continue
            _pn, pr, ev = proj_ev
            refs = []
            for di in ev.defs:
                for w in pr.defs[di][1]:
                    key = (w.bank, w.index)
                    if key not in wave_index:
                        wave_index[key] = len(wave_list)
                        wave_list.append((w.bank, w.index, w.file.split("/")[-1]))
                    refs.append((wave_index[key], max(1, w.weight)))
            if refs:
                events.append(BankEvent(stype, mat, sid, ev.volume, ev.min_distance, ev.max_distance, refs, ev_name))
                hit_any = True
                resolved_materials.add(mat)
                if stype == TYPE_ARMOR and ev_name == f"c{sid:09d}" and armor_mat > 0:
                    literal_armor.append((stype, sid, ev_name))
        if not hit_any:
            missing.append((stype, sid, cands[-1][1]))
    # decode + encode the waveforms (cached by content)
    banks: dict[str, list[FsbSample]] = {}
    encoded: list[tuple[np.ndarray, bytes, int] | None] = []
    for bank, index, file in wave_list:
        if bank not in banks:
            p = sound_dir / f"{bank}.fsb"
            banks[bank] = read_fsb4(p.read_bytes()) if p.exists() else []
        if index >= len(banks[bank]):
            encoded.append(None)
            missing.append((-1, index, f"{bank}:{file} not in the bank"))
            continue
        s = banks[bank][index]
        if s.length / max(1, s.freq) > max_seconds:
            encoded.append(None)
            skipped_long.append(f"{bank}:{s.name}")
            continue
        key = hashlib.blake2b(s.data + f"{sample_rate}|v1".encode(), digest_size=12).hexdigest()
        cached = cache_dir / f"{key}.npz" if cache_dir else None
        if cached is not None and cached.exists():
            z = np.load(cached)
            encoded.append((z["coefs"], z["adpcm"].tobytes(), int(z["n"])))
            continue
        pcm = to_mono_rate(decode_sample(s), s.freq, sample_rate)
        coefs, adpcm = dsp_encode(pcm)
        encoded.append((coefs, adpcm, len(pcm)))
        if cached is not None:
            cached.parent.mkdir(parents=True, exist_ok=True)
            np.savez(cached, coefs=coefs, adpcm=np.frombuffer(adpcm, np.uint8), n=np.int64(len(pcm)))
    # drop variants whose waveform was not encoded; renumber the samples that remain
    kept = [i for i, e in enumerate(encoded) if e is not None]
    renum = {old: new for new, old in enumerate(kept)}
    out_events = []
    for e in events:
        refs = [(renum[s], w) for s, w in e.samples if s in renum]
        if refs:
            e.samples = refs
            out_events.append(e)
    out_events.sort(key=lambda e: (e.type, e.id, e.material))
    samples = [encoded[i] for i in kept]
    ahead = read_ahead([(e.type, e.id, e.samples) for e in out_events], [len(s[1]) for s in samples], keep, keep_bytes)
    write_bank(out_path, out_events, samples, [wave_list[i][2] for i in kept], sample_rate, streamed, ahead)
    total = sum(len(encoded[i][1]) for i in kept)
    return {"events": len(out_events), "samples": len(kept), "adpcm_bytes": total,
            "kept_bytes": sum(len(samples[s][1]) for s in ahead),
            "seconds": round(sum(encoded[i][2] for i in kept) / sample_rate, 2), "missing": missing[:40],
            "missing_count": len(missing), "skipped_long": skipped_long,
            "fev": [n for n, _ in projects], "literal_armor_events": literal_armor,
            "floor_family_bases": sorted(sid for stype, sid in tae_sounds
                                         if stype == TYPE_FLOOR and sid > 0 and sid % 1000 == 0)}


def read_ahead(events, sizes: list[int], keep: set[tuple[int, int]], room: int) -> set[int]:
    """The samples a streamed bank reads ahead: the heaviest variant of the `keep` sounds, the shortest first, up to
    `room` bytes in all. `events`: (type, id, [(sample, weight)])."""
    ahead = set()
    for s in sorted({max(refs, key=lambda r: r[1])[0] for kind, sid, refs in events if (kind, sid) in keep},
                    key=lambda s: (sizes[s], s)):
        room -= sizes[s]
        if room < 0:
            break
        ahead.add(s)
    return ahead


def stream_bank(data: bytes, keep: set[tuple[int, int]], keep_bytes: int) -> bytes:
    """A finished bank, marked as build_sound_bank marks a `streamed` one; its sounds and samples stay as they are."""
    c = F.read_container(data, F.SOUND_MAGIC, F.SOUND_VERSION)
    info = list(c.section("SINF", F.SOUND_INFO)[0])
    info[4] |= F.SOUND_BANK_STREAMED
    variants, samples = c.section("SVAR", F.SOUND_VARIANT), c.section("SSMP", F.SOUND_SAMPLE)
    ahead = read_ahead([(e[0], e[3], variants[e[4]:e[4] + e[5]]) for e in c.section("SEVT", F.SOUND_EVENT)],
                       [s[1] for s in samples], keep, keep_bytes)
    marked = {"SINF": F.SOUND_INFO.pack(*info),
              "SSMP": b"".join(F.SOUND_SAMPLE.pack(*s[:4], F.SOUND_SAMPLE_KEEP if i in ahead else 0, *s[5:])
                               for i, s in enumerate(samples))}
    w = F.ContainerWriter(F.SOUND_MAGIC, F.SOUND_VERSION)
    for tag in c.sections:
        payload, count = c.section(tag)
        w.add_section(tag, marked.get(tag, payload), count)
    return w.build()


def write_bank(path: Path, events: list[BankEvent], samples: list[tuple[np.ndarray, bytes, int]], names: list[str],
               sample_rate: int = SAMPLE_RATE, streamed: bool = False, ahead: set[int] = frozenset()):
    variants = []
    ev_recs = []
    for e in events:
        first = len(variants)
        variants.extend(e.samples)
        ev_recs.append(F.SOUND_EVENT.pack(e.type, 0, e.material, e.id, first, len(e.samples), float(e.volume),
                                          float(e.min_distance), float(e.max_distance)))
    blob = bytearray()
    smp_recs = []
    for i, ((coefs, adpcm, n), name) in enumerate(zip(samples, names)):
        off = F.align(len(blob), 16)
        blob.extend(b"\0" * (off - len(blob)))
        blob.extend(adpcm)
        smp_recs.append(F.SOUND_SAMPLE.pack(off, len(adpcm), n, sample_rate, F.SOUND_SAMPLE_KEEP if i in ahead else 0, *[int(c) for c in coefs],
                                            adpcm[0] if adpcm else 0, 0, 0, 0, F.fixed_str(name, 24)))
    blob.extend(b"\0" * (F.align(len(blob), 16) - len(blob)))
    w = F.ContainerWriter(F.SOUND_MAGIC, F.SOUND_VERSION)
    w.add_section("SINF", F.SOUND_INFO.pack(len(ev_recs), len(variants), len(smp_recs), sample_rate,
                                            F.SOUND_BANK_STREAMED if streamed else 0, 0, 0, 0), 1)
    w.add_section("SEVT", b"".join(ev_recs), len(ev_recs))
    w.add_section("SVAR", b"".join(F.SOUND_VARIANT.pack(s, wt) for s, wt in variants), len(variants))
    w.add_section("SSMP", b"".join(smp_recs), len(smp_recs))
    w.add_section("SDAT", bytes(blob), 1)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(w.build())


def add_missing_bank_events(base: bytes, additions: bytes) -> tuple[bytes, dict]:
    """Offline source additions without changing any existing event or waveform.

    Rebuilding a map bank from character cues alone omits cinematic/ambient
    definitions. Keep the authoritative bank and add only absent exact keys.
    No runtime mixer/decoder or bank format changes are involved.
    """
    from .validate import validate_sound_bytes
    for blob in (base, additions):
        errors = validate_sound_bytes(blob)['errors']
        if errors:
            raise ValueError(f'cannot extend invalid sound bank: {errors}')
    a = F.read_container(base, F.SOUND_MAGIC, F.SOUND_VERSION)
    b = F.read_container(additions, F.SOUND_MAGIC, F.SOUND_VERSION)
    info = list(a.section('SINF', F.SOUND_INFO)[0])
    if info[3] != b.section('SINF', F.SOUND_INFO)[0][3]:
        raise ValueError('sound bank sample-rate mismatch')
    events = a.section('SEVT', F.SOUND_EVENT)
    variants = a.section('SVAR', F.SOUND_VARIANT)
    samples = a.section('SSMP', F.SOUND_SAMPLE)
    audio = bytearray(a.section('SDAT')[0])
    extra_variants = b.section('SVAR', F.SOUND_VARIANT)
    extra_samples = b.section('SSMP', F.SOUND_SAMPLE)
    extra_audio = b.section('SDAT')[0]
    keys = {(r[0], r[2], r[3]) for r in events}
    signatures = {(r[2:], bytes(audio[r[0]:r[0]+r[1]])): i for i, r in enumerate(samples)}
    added = []
    for event in b.section('SEVT', F.SOUND_EVENT):
        key = (event[0], event[2], event[3])
        if key in keys:
            continue
        first = len(variants)
        for index, weight in extra_variants[event[4]:event[4]+event[5]]:
            sample = extra_samples[index]
            pcm = extra_audio[sample[0]:sample[0]+sample[1]]
            signature = (sample[2:], pcm)
            target = signatures.get(signature)
            if target is None:
                target = len(samples)
                if target >= 65536:
                    raise ValueError('sound bank sample index exceeds source format')
                offset = F.align(len(audio), 16)
                audio.extend(b'\0'*(offset-len(audio)))
                audio.extend(pcm)
                samples.append((offset, *sample[1:]))
                signatures[signature] = target
            variants.append((target, weight))
        events.append((*event[:4], first, event[5], *event[6:]))
        keys.add(key)
        added.append(key)
    events.sort(key=lambda r: (r[0], r[3], r[2]))
    info[:3] = [len(events), len(variants), len(samples)]
    writer = F.ContainerWriter(F.SOUND_MAGIC, F.SOUND_VERSION)
    writer.add_section('SINF', F.SOUND_INFO.pack(*info), 1)
    for tag, rows, fmt in (('SEVT', events, F.SOUND_EVENT), ('SVAR', variants, F.SOUND_VARIANT), ('SSMP', samples, F.SOUND_SAMPLE)):
        writer.add_section(tag, b''.join(fmt.pack(*row) for row in rows), len(rows))
    audio.extend(b'\0'*(F.align(len(audio), 16)-len(audio)))
    writer.add_section('SDAT', bytes(audio), 1)
    result = writer.build()
    errors = validate_sound_bytes(result)['errors']
    if errors:
        raise ValueError(f'invalid extended source sound bank: {errors}')
    return result, dict(added_keys=added, bytes_before=len(base), bytes_after=len(result), existing_events_preserved=True)


def tae_sounds_of(dsa_bytes: bytes) -> set[tuple[int, int]]:
    """(sound type, sound id) of DS1 PlaySound 128/129/130 in a converted .dsa."""
    c = F.read_character(dsa_bytes)
    out = set()
    for typ, _s, _e, psize, _r, params in c.section("EVNT", F.TAE_EVENT):
        if typ in TAE_SOUND_SIZES and psize >= TAE_SOUND_SIZES[typ]:
            st, sid = struct.unpack_from("<ii", params, 0)
            if st >= 0 and sid >= 0:
                out.add((st, sid))
    return out


def tae_sound_dummy_refs(c) -> set[int]:
    """FLVER dummy references of the DS1 PlaySound 129/130 events in a parsed .dsa (F.read_character)."""
    return {struct.unpack_from('<i', p, 8)[0]
            for typ, _s, _e, size, _r, p in c.section('EVNT', F.TAE_EVENT)
            if typ in (129, 130) and size >= 16 and struct.unpack_from('<i', p, 8)[0] >= 0}


def bind_sound_dummies(data: bytes, flver, extra_refs=()) -> tuple[bytes, dict]:
    """Append source sound emitters and explicit source points to optional DMY1.

    Uses the converted skeleton's inverse bind matrices and original FLVER parent/attach names.
    Does not resample animation, alter geometry, or invent a point when a source reference is absent.
    Existing combat references retain their indices. Also usable for a metadata-only
    upgrade; extra_refs lets player projectile points reuse this exact binding path.
    """
    c = F.read_character(data)
    refs = tae_sound_dummy_refs(c)
    extra_refs = tuple(extra_refs)
    if any(not isinstance(ref, int) or not 0 <= ref <= 65535 for ref in extra_refs):
        raise ValueError('explicit source dummy reference out of range')
    refs = sorted(refs | set(extra_refs))
    report = {'requested': refs, 'added': [], 'unavailable': []}
    if not refs:
        return data, report
    bones = c.section('BONE', F.CHAR_BONE)
    names = {}
    for i, row in enumerate(bones):
        names.setdefault(row[-1].split(b'\0')[0], []).append(i)
    dummies = c.section('DMY1', F.CHAR_DUMMY, required=False)
    existing = {d[0] for d in dummies}
    by_ref = {}
    for d in flver.dummies:
        by_ref.setdefault(int(d.reference_id), []).append(d)
    for ref in refs:
        if ref in existing:
            continue
        matches = by_ref.get(ref, [])
        reason = None
        if len(matches) != 1 or ref > 65535:
            reason = 'missing or ambiguous original FLVER dummy'
        else:
            d = matches[0]
            if d.attach_bone_index < 0 or d.attach_bone_index >= len(flver.bones):
                reason = 'dummy has no exported attach bone'
            else:
                key = F.fixed_str(flver.bones[d.attach_bone_index].name, 24).split(b'\0')[0]
                attach = names.get(key, [])
                if len(attach) != 1:
                    reason = 'missing or ambiguous exported attach bone'
        if reason:
            report['unavailable'].append({'ref': ref, 'reason': reason})
            continue
        pos = np.asarray(list(d.translate)[:3], dtype=np.float64) * np.array([1, 1, -1])
        if d.parent_bone_index >= 0:
            if d.parent_bone_index >= len(flver.bones):
                report['unavailable'].append({'ref': ref, 'reason': 'invalid parent bone'})
                continue
            key = F.fixed_str(flver.bones[d.parent_bone_index].name, 24).split(b'\0')[0]
            parent = names.get(key, [])
            if len(parent) != 1:
                report['unavailable'].append({'ref': ref, 'reason': 'missing or ambiguous exported parent bone'})
                continue
            inv = np.eye(4); inv[:3, :] = np.asarray(bones[parent[0]][2:14]).reshape(3, 4)
            try:
                bind = np.linalg.inv(inv)
            except np.linalg.LinAlgError:
                report['unavailable'].append({'ref': ref, 'reason': 'singular inverse bind matrix'})
                continue
            pos = bind[:3, :3] @ pos + bind[:3, 3]
        if not np.isfinite(pos).all() or np.abs(pos).max() > 100:
            report['unavailable'].append({'ref': ref, 'reason': 'invalid source dummy position'})
            continue
        dummies.append((ref, attach[0], *pos)); report['added'].append(ref)
    if not report['added']:
        return data, report
    payload = b''.join(F.CHAR_DUMMY.pack(*d) for d in dummies)
    writer = F.ContainerWriter(F.CHAR_MAGIC, c.version)
    for tag in c.sections:
        writer.add_section(tag, payload, len(dummies)) if tag == 'DMY1' else writer.add_section(tag, *c.section(tag))
    if 'DMY1' not in c.sections:
        writer.add_section('DMY1', payload, len(dummies))
    return writer.build(), report
