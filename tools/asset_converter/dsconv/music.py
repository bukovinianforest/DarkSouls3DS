"""Source MSB music -> DSE1 intro + loop, using the existing streamed DSP format.

Separate streams preserve sub-block loop boundaries. Both have identical DSP coefficients;
the backend queues the loop directly after the intro without changing channel configuration.
No track selection, fades or music timing are inferred from a nearby ambient emitter.
"""
from pathlib import Path
import hashlib

import numpy as np

from . import ambience as AM
from . import sound as SD


def resolve_music(msb, sound_dir: Path, fev_names: list[str], entity: int):
    events = [e for e in msb.sounds if int(e.entity_id) == entity and int(e.sound_type) == 6]
    if len(events) != 1:
        raise ValueError(f"expected one MSB type-6 music entity {entity}, got {len(events)}")
    event = events[0]
    name = f"m{int(event.sound_id):09d}"
    matches = []
    for project in fev_names:
        path = sound_dir / f"{project}.fev"
        if not path.exists():
            continue
        pr = SD.read_fev(path.read_bytes())
        if name in pr.events:
            matches.append((path, pr, pr.events[name]))
    if len(matches) != 1:
        raise ValueError(f"ambiguous or missing music FEV {name}")
    path, pr, fe = matches[0]
    waves = [w for d in fe.defs for w in pr.defs[d][1]]
    if len(waves) != 1:
        raise ValueError(f"unsupported layered/variant music {name}: {len(waves)} waves")
    wave = waves[0]
    bank = sound_dir / f"{wave.bank}.fsb"
    sample = SD.read_fsb4(bank.read_bytes())[wave.index]
    if not 0 < sample.loop_start <= sample.loop_end < sample.length or sample.channels != 2:
        raise ValueError(f"unsupported music loop/channels for {name}")
    return event, fe, sample, {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in (path, bank)}


def build_music(msb, sound_dir: Path, fev_names: list[str], out_path: Path,
                cache_dir: Path | None = None, entity: int = 1813800) -> dict:
    event, fe, sample, hashes = resolve_music(msb, sound_dir, fev_names, entity)
    pcm = AM.to_rate(SD.decode_sample(sample), sample.freq)
    # End is inclusive in FSB. Quantization is at most one output sample, never a stream block.
    first = (sample.loop_start * SD.SAMPLE_RATE + sample.freq // 2) // sample.freq
    end = ((sample.loop_end + 1) * SD.SAMPLE_RATE + sample.freq // 2) // sample.freq
    if not 0 < first < end <= len(pcm):
        raise ValueError("music loop does not fit resampled waveform")
    coefs = [np.clip(np.rint(SD._choose_coefs(pcm[:end, c].astype(np.float64)) * 2048),
                     -32768, 32767).astype(np.int16).ravel() for c in range(pcm.shape[1])]
    encoded = [(f"{sample.name[:-4]}.{suffix}", len(part), AM.encode_stream(part, cache_dir, coefs))
               for suffix, part in (("intro", pcm[:first]), ("loop", pcm[first:end]))]
    # The emitter identifies the scripted event and stores the source FEV gain, not spatial panning.
    emitters = [(int(event.sound_id), 0, AM.SHAPE_POINT, np.zeros(3), np.zeros(3), np.eye(3),
                 fe.volume, 0., 0., str(entity))]
    report = AM.write_streams(out_path, emitters, encoded)
    report.update(entity=entity, sound_id=int(event.sound_id), fev_event=fe.name, volume=fe.volume,
                  source_samples=sample.length, source_rate=sample.freq, source_loop_start=sample.loop_start,
                  source_loop_end_inclusive=sample.loop_end, intro_samples=first, loop_samples=end-first,
                  source_hashes=hashes, playback="stream 0 once, then stream 1 loops; stereo, no spatial attenuation")
    return report
