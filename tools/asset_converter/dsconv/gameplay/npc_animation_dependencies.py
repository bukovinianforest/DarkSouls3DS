"""Reachable native locomotion -> original source clips -> exported DSA validation.

These three model families were audited against their own DSR ANIBND/TAE.
Offset lookup matches actorAnimationId; an absent offset uses a real base clip.
Unreferenced source animations are deliberately not dependencies.
"""
import numpy as np
from .. import formats as F

FAMILIES = {model: dict(idle=0, walk=200, approach=200, chase=500,
                       return_home=200, backward=201, right=202, left=203)
            for model in ('c2500', 'c2540', 'c2550')}


def resolve(model, offset, available):
    if model not in FAMILIES:
        return {}
    result = {}
    for state, base in FAMILIES[model].items():
        clip = offset + base if offset + base in available else base
        if clip not in available:
            raise ValueError(f'{model}: required source {state} clip {clip} absent (offset {offset})')
        result[state] = clip
    return result


def required_clips(data, model):
    available = set(data['models'][model]['windows']['clips'])
    return {clip for actor in data['actors'] if actor['model'] == model
            for clip in resolve(model, actor['offset'], available).values()}


def validate(data, model, blob):
    from ..validate import validate_character_bytes
    result = validate_character_bytes(blob)
    if result['errors']:
        raise ValueError(f'{model}: invalid skeleton/animation data: {result["errors"]}')
    dsa = F.read_character(blob)
    info = dsa.section('INFO', F.CHAR_INFO)[0]
    tracks = info[2]
    clips = {row[0]: row for row in dsa.section('ANIM', F.CHAR_ANIM)}
    keys = dsa.section('KEYS')[0]
    events = dsa.section('EVNT', F.TAE_EVENT)
    roots = dsa.section('RMIX', F.CHAR_ROOT_MOTION)
    indices = {row[0]: i for i,row in enumerate(dsa.section('ANIM', F.CHAR_ANIM))}
    report = []
    for clip in sorted(required_clips(data, model)):
        if clip not in clips:
            raise ValueError(f'{model}: exported DSA missing required locomotion clip {clip}')
        row = clips[clip]
        samples = np.frombuffer(keys, dtype='<i2', count=row[1]*tracks*8,
                                offset=row[6]).reshape(row[1], tracks, 8)
        changed = int(np.count_nonzero(np.any(samples[:, :, :7] != samples[0, :, :7], axis=(0,2))))
        if clip % 10000 != 0 and not changed:
            raise ValueError(f'{model}: required locomotion clip {clip} has no keyed bone motion')
        # Original stationary idle has no extracted reference-frame motion.
        # Moving families do; never invent a zero curve to satisfy validation.
        if clip % 10000 != 0 and not roots[indices[clip]][1]:
            raise ValueError(f'{model}: required locomotion clip {clip} missing root-motion samples')
        source = data['models'][model].get('locomotion_events', {}).get(str(clip))
        if source is not None:
            actual = events[row[7]:row[7]+row[8]]
            if len(actual) != len(source):
                raise ValueError(f'{model}: clip {clip} TAE dependency count changed')
            for event, original in zip(actual, source):
                params=bytes.fromhex(original['params'])
                # The existing source parser infers a span up to the next event
                # data block. A last event's span can include following metadata.
                # Preserve DSA1's declared span + 16-byte prefix; native sound
                # events consume 8 (128) or 12 (129/130) bytes, all preserved.
                needed={128:8,129:12,130:12}.get(original['type'],0)
                if len(params)<needed:
                    raise ValueError(f'{model}: clip {clip} truncated required TAE {original["type"]}')
                if (event[0] != original['type'] or abs(event[1]-original['start']) > 1e-5 or
                        abs(event[2]-original['end']) > 1e-5 or
                        event[3] != len(params) or event[5][:min(16,len(params))] != params[:16]):
                    raise ValueError(f'{model}: clip {clip} TAE source data changed')
        report.append(dict(clip=clip,frames=row[1],duration=row[4],changed_bones=changed,
                           root_samples=roots[indices[clip]][1],events=row[8]))
    return report
