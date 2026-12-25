"""Source ODLG voice IDs -> finite mono DSE1 streams, using the existing DSP converter.

No new asset format: emitter sound_id is the TalkParam voice_id and emitter.stream its waveform.
FEV stubs without wave definitions do not count as bindings. Layered/variant/ambiguous voices fail
conversion; the converter never substitutes a nearby voice or a TAE combat sound.
"""
from pathlib import Path
import hashlib
import math

import numpy as np

from . import ambience as AM, sound as SD
from .gameplay.oscar_dialogue import HEADER, RECORD, MAGIC, VERSION, MAX_RECORDS, MAX_TEXT_BYTES, fnv1a


def voice_ids(blob: bytes) -> list[int]:
    if len(blob) < HEADER.size:
        raise ValueError('truncated ODLG header')
    magic, version, count, size, checksum = HEADER.unpack_from(blob)
    if magic != MAGIC or version != VERSION or not 0 < count <= MAX_RECORDS or size != len(blob)-HEADER.size \
            or fnv1a(blob[HEADER.size:]) != checksum:
        raise ValueError('invalid ODLG header/checksum')
    at = HEADER.size
    ids = set()
    for _ in range(count):
        if at+RECORD.size > len(blob):
            raise ValueError('truncated ODLG record')
        state, row, msg, voice, length = RECORD.unpack_from(blob, at)
        at += RECORD.size
        if not state or not msg or not 0 < length <= MAX_TEXT_BYTES or at+length > len(blob):
            raise ValueError('invalid ODLG record')
        at += length
        if voice:
            ids.add(voice)
    if at != len(blob):
        raise ValueError('trailing ODLG bytes')
    return sorted(ids)


def bound_voices(sound_dir: Path, projects: list[str], ids) -> set[int]:
    """Those of `ids` the game has a recording for: a few lines of its dialogue have none."""
    names = set()
    for name in projects:
        names.update(n for n, e in SD.read_fev((sound_dir/f'{name}.fev').read_bytes()).events.items() if e.defs)
    return {i for i in ids if f'v{i:09d}' in names}


def resolve_voices(sound_dir: Path, projects: list[str], ids: list[int]):
    parsed = []
    hashes = {}
    for name in sorted(set(projects)):
        path = sound_dir/f'{name}.fev'
        raw = path.read_bytes()
        parsed.append((name, SD.read_fev(raw)))
        hashes[path.name] = hashlib.sha256(raw).hexdigest()
    banks = {}
    resolved = []
    for voice in sorted(set(ids)):
        name = f'v{voice:09d}'
        matches = [(project, p, p.events[name]) for project, p in parsed
                   if name in p.events and p.events[name].defs]
        if len(matches) > 1:  # frpg.fev repeats the bindings of the other projects: the one that owns the wave bank counts
            waves = [[w for d in event.defs for w in p.defs[d][1]] for _project, p, event in matches]
            if all(w == waves[0] for w in waves):
                matches = [m for m, w in zip(matches, waves) if w and all(m[0] == x.bank for x in w)] or matches
        if len(matches) != 1:
            raise ValueError(f'{name}: expected one concrete FEV binding, got {len(matches)}')
        project, p, event = matches[0]
        waves = [w for d in event.defs for w in p.defs[d][1]]
        if len(waves) != 1 or not math.isfinite(event.volume) or not 0 < event.volume <= 1:
            raise ValueError(f'{name}: unsupported layered/variant/gain binding')
        wave = waves[0]
        if wave.bank not in banks:
            path = sound_dir/f'{wave.bank}.fsb'
            raw = path.read_bytes()
            banks[wave.bank] = SD.read_fsb4(raw)
            hashes[path.name] = hashlib.sha256(raw).hexdigest()
        if not 0 <= wave.index < len(banks[wave.bank]):
            raise ValueError(f'{name}: invalid FSB index {wave.index}')
        sample = banks[wave.bank][wave.index]
        if sample.channels != 1 or sample.length <= 0 or sample.freq <= 0 or sample.name != f'{name}.wav':
            raise ValueError(f'{name}: unsupported or mismatched voice sample {sample.name}')
        resolved.append((voice, project, event, wave, sample))
    return resolved, hashes


def build_voices(odlg: Path, sound_dir: Path, projects: list[str], out: Path, cache: Path | None = None, *, extra_odlgs: tuple[Path, ...] = (), extra_ids=(), death_cue: bool = False) -> dict:
    blob = odlg.read_bytes() if odlg else b""
    ids = sorted(set(voice_ids(blob) if blob else []).union(extra_ids, *(voice_ids(p.read_bytes()) for p in extra_odlgs)))
    if not ids and not death_cue:
        raise ValueError('ODLG has no spoken lines')
    resolved, hashes = resolve_voices(sound_dir, projects, ids)
    emitters, encoded, rows = [], [], []
    for voice, project, event, wave, sample in resolved:
        pcm = AM.to_rate(SD.decode_sample(sample), sample.freq)
        index = len(encoded)
        encoded.append((event.name, len(pcm), AM.encode_stream(pcm, cache)))
        # A few lines have no far limit in the game (1e9 m); dialogue is centered, so the distance only has to be valid.
        emitters.append((voice, index, AM.SHAPE_POINT, np.zeros(3), np.zeros(3), np.eye(3),
                         event.volume, event.min_distance, min(event.max_distance, 999.), event.name))
        rows.append(dict(voice_id=voice, event=event.name, project=project, bank=wave.bank, index=wave.index,
                         source_samples=sample.length, source_rate=sample.freq, samples=len(pcm),
                         source_gain=event.volume, waveform_sha256=hashlib.sha256(sample.data).hexdigest()))
    if death_cue:
        # Source frpg_main FEV s000007800 -> definition "dead" -> FSB dead.wav.
        fev_raw=(sound_dir/'frpg_main.fev').read_bytes()
        fsb_raw=(sound_dir/'frpg_main.fsb').read_bytes()
        project=SD.read_fev(fev_raw); event=project.events['s000007800']
        definitions=[project.defs[i] for i in event.defs]
        if len(definitions)!=1 or definitions[0][0]!='dead' or len(definitions[0][1])!=1:
            raise ValueError('death cue binding changed')
        wave=definitions[0][1][0]; sample=SD.read_fsb4(fsb_raw)[wave.index]
        if wave.bank!='frpg_main' or sample.name!='dead.wav' or sample.channels!=1:
            raise ValueError('death waveform changed')
        pcm=AM.to_rate(SD.decode_sample(sample),sample.freq)
        index=len(encoded);encoded.append((event.name,len(pcm),AM.encode_stream(pcm,cache)))
        emitters.append((7800,index,AM.SHAPE_POINT,np.zeros(3),np.zeros(3),np.eye(3),
                         event.volume,event.min_distance,event.max_distance,event.name))
        hashes.update({'frpg_main.fev':hashlib.sha256(fev_raw).hexdigest(),'frpg_main.fsb':hashlib.sha256(fsb_raw).hexdigest()})
        rows.append(dict(voice_id=7800,event=event.name,bank=wave.bank,index=wave.index,
                         source_rate=sample.freq,source_samples=sample.length,source_gain=event.volume,
                         waveform_sha256=hashlib.sha256(sample.data).hexdigest()))
    report = AM.write_streams(out, emitters, encoded)
    report.update(voices=rows, source_hashes=hashes, odlg_sha256=hashlib.sha256(blob).hexdigest(),
                  extra_odlg_sha256={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in extra_odlgs},
                  playback='finite mono, source FEV gain, centered dialogue; stop on advance/cancel/death/unload')
    return report
