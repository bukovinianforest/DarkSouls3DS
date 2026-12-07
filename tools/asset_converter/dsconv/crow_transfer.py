"""Original 180125/100225 assets for the existing DCC/DCA/DCS players.

Each cut/root has its own DCA so the 225-bone crow never needs the whole flight in RAM.
Existing sound payloads are retained; only absent cinematic event keys are appended.
"""
from pathlib import Path
import hashlib
import json
from . import formats as F
from .cutscene_actor import extract_actor_tracks, compact_constant_frames, encode_tracks, validate_tracks, OBJECT_VERSION, VERSION
from .cutscene_camera import export_camera_binder
from .cutscene_audio import export_cues, read_remo_cues
from .sound import build_sound_bank
from .validate import validate_sound_bytes

SCENES = ((180125, 'm18_01_00_00', 200.0, (5, 10, 20)),
          (100225, 'm10_02_00_00', 0.0, (110, 120)))
RETURN_SCENES = ((100230, 'm10_02_00_00', 0.0, (10, 20, 40)),
                 (180130, 'm18_01_00_00', 200.0, (10,)),
                 (180126, 'm18_01_00_00', 200.0, (10, 100)),
                 (100226, 'm10_02_00_00', 0.0, (10,)))


def merge_sound_banks(original: bytes, extra: bytes) -> bytes:
    """Preserve original events, variants, samples and encoded data, without re-encoding."""
    banks = [F.read_container(b, F.SOUND_MAGIC, F.SOUND_VERSION) for b in (original, extra)]
    for b in (original, extra):
        if validate_sound_bytes(b)['errors']:
            raise ValueError('invalid sound input')
    old, new = banks
    events = list(old.section('SEVT', F.SOUND_EVENT))
    variants = list(old.section('SVAR', F.SOUND_VARIANT))
    samples = list(old.section('SSMP', F.SOUND_SAMPLE))
    blob = bytearray(old.section('SDAT')[0])
    keys = {(e[0], e[3], e[2]) for e in events}
    new_samples = new.section('SSMP', F.SOUND_SAMPLE)
    new_variants = new.section('SVAR', F.SOUND_VARIANT)
    new_blob = new.section('SDAT')[0]
    mapped = {}
    for event in new.section('SEVT', F.SOUND_EVENT):
        if (event[0], event[3], event[2]) in keys:
            continue
        first = len(variants)
        for index, weight in new_variants[event[4]:event[4]+event[5]]:
            if index not in mapped:
                s = new_samples[index]
                offset = F.align(len(blob), 16)
                blob.extend(bytes(offset-len(blob)))
                blob.extend(new_blob[s[0]:s[0]+s[1]])
                mapped[index] = len(samples)
                samples.append((offset, *s[1:]))
            variants.append((mapped[index], weight))
        events.append((*event[:4], first, event[5], *event[6:]))
    events.sort(key=lambda e: (e[0], e[3], e[2]))
    writer = F.ContainerWriter(F.SOUND_MAGIC, F.SOUND_VERSION)
    info = old.section('SINF', F.SOUND_INFO)[0]
    writer.add_section('SINF', F.SOUND_INFO.pack(len(events), len(variants), len(samples), *info[3:]), 1)
    for tag, layout, rows in (('SEVT', F.SOUND_EVENT, events), ('SVAR', F.SOUND_VARIANT, variants),
                              ('SSMP', F.SOUND_SAMPLE, samples)):
        writer.add_section(tag, b''.join(layout.pack(*r) for r in rows), len(rows))
    writer.add_section('SDAT', bytes(blob), 1)
    data = writer.build()
    if validate_sound_bytes(data)['errors']:
        raise ValueError('invalid merged sound bank')
    return data


def export(source: Path, assets: Path, cache: Path, scenes=SCENES) -> dict:
    """assets is a private copy of an accepted bundle, never the accepted bundle itself."""
    report = {}
    cache.mkdir(parents=True, exist_ok=True)
    from .gameparam import scan_gameparam
    from . import player as P
    tables,_=scan_gameparam(source)
    armor=P.resolve_equipment(tables,P.DEFAULT_PLAYER)[0]
    body=next(a for a in armor if tables['EquipParamProtector'].rows[a]['equipModelCategory']==2)
    armor_material=int(tables['EquipParamProtector'].rows[body]['defenseMaterial'])
    for scene, map_id, origin, cuts in scenes:
        path = source/'remo'/f'scn{scene}.remobnd.dcx'
        directory = assets/'maps'/map_id
        camera, camera_report = export_camera_binder(path)
        if tuple(camera_report['cut_ids']) != cuts:
            raise ValueError(f'{scene}: source cuts changed')
        (directory/f'cutscene_{scene}.dcc').write_bytes(camera)
        sound, sound_report = export_cues(path)
        (directory/f'cutscene_{scene}.dcs').write_bytes(sound)
        roots=('c0000_0000','c3510_0000','c0000_0018') if scene==100225 else ('c0000_0000','c3510_0000','o8550')
        tracks, actor_report = extract_actor_tracks(path, only_root=roots,
            world_y_offset=origin, model_aliases={'c0000_0018':'n6270'})
        files = {}
        for track in tracks:
            filename = f'cutscene_{scene}_{track.cut_id:04d}_{track.root_name}.dca'
            data = encode_tracks([compact_constant_frames(track)],version=OBJECT_VERSION if not track.bones else VERSION)
            (directory/filename).write_bytes(data)
            files[filename] = dict(validation=validate_tracks(data), sha256=hashlib.sha256(data).hexdigest())
        cues = {(c.sound_type, c.sound_id) for c in read_remo_cues(path)}
        # Accepted first-journey DCC/DCA/DCS stay byte-identical. Later character
        # bank conversions had omitted some of their original playable events;
        # retain those source bindings when adding return audio to the same bank.
        prior=180125 if map_id=='m18_01_00_00' else 100225
        cues |= {(c.sound_type,c.sound_id) for c in read_remo_cues(source/'remo'/f'scn{prior}.remobnd.dcx')}
        extra = cache/f'{scene}-sounds.dsb'
        sound_build = build_sound_bank(source/'sound', [f'frpg_p{scene}',f'frpg_p{prior}','frpg_p180125','frpg_c3510','frpg_c0000','frpg_main'],
            cues, set(range(1,33)), armor_material, extra, cache/'dsp', max_seconds=9.0)
        bank = directory/'sounds.dsb'
        bank.write_bytes(merge_sound_banks(bank.read_bytes(), extra.read_bytes()))
        report[str(scene)] = dict(source_sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
            camera=camera_report, actors=actor_report, files=files, audio=sound_report, sound_build=sound_build,
            sound_validation=validate_sound_bytes(bank.read_bytes()))
    return report


def visibility_header(report: dict) -> str:
    text = '#pragma once\n#include <cstdint>\n// Generated by dsconv.crow_transfer from each REMO cut and its MSB collision display groups.\nnamespace ds::gameplay::crow_source {\n'
    text += 'struct Visibility { uint32_t scene, cut, groups[4]; };\ninline constexpr Visibility kVisibility[]={\n'
    for scene,_,_,_ in (*SCENES,*RETURN_SCENES):
        if str(scene) not in report:
            continue
        for cut, groups in report[str(scene)]['actors']['collision_display_groups'].items():
            if not any(groups):
                raise ValueError(f'{scene}/{cut}: source collision visibility is empty')
            text += f'    {{{scene}, {cut}, {{{", ".join(hex(g)+"u" for g in groups)}}}}},\n'
    return text+'};\n}\n'


def export_crow(source: Path, assets: Path, cache: Path, tex3ds: Path) -> dict:
    from .character import convert_character
    from .textures import Tex3dsConverter
    from .profiles import get_profile
    import shutil
    output = cache/'crow'
    result = convert_character(source/'chr', 'c3510', [], output,
        Tex3dsConverter(tex3ds, cache/'textures'), get_profile('low'), anim_ids=())
    for _, map_id, _, _ in SCENES:
        shutil.copytree(output, assets/'maps'/map_id/'cinematics'/'c3510', dirs_exist_ok=True)
    return result.__dict__
