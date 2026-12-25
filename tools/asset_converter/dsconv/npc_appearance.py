"""Bounded appearance binding for the existing male c0000 NPC assembly.

Hair selection is source-backed. RGB multiplication of the source diffuse is an offline
approximation of the native hair-colour shader, not a reconstruction of FaceGen morphs.
"""
import hashlib
import numpy as np
from . import textures as T


def hair_part(tables, entity, parts_dir, *, sex='M', hollow=False):
    init = entity if isinstance(entity, dict) else tables['CharaInitParam'].rows[entity]
    face_id = int(init['npcPlayerFaceGenId'])
    face = tables['FaceGenParam'].rows[face_id]
    style = int(face['hairStyle'])
    rgb = [int(face[f'hairColor_{c}']) for c in 'RGB']
    if style < 0 or style > 9999 or any(v < 0 or v > 255 for v in rgb):
        raise ValueError(f'NPC {entity}: invalid source hair data')
    part = f'HR_{sex}_{style:04d}'
    if hollow and (parts_dir/f'{part}_M.partsbnd.dcx').is_file():
        part += '_M'
    path = parts_dir/f'{part}.partsbnd.dcx'
    if not path.is_file():
        raise ValueError(f'NPC {entity}: missing source hair {part}')
    return dict(entity=face_id if isinstance(entity, dict) else entity, facegen_id=face_id, hair_style=style, part=part, rgb=rgb,
                source_sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
                scope='male base assembly; source hair mesh, approximate offline RGB tint; face morph unsupported')


def bind_hair_colour(binders, appearance):
    from soulstruct.flver import FLVER
    from .materials import texture_stem
    part = appearance['part']
    raw = next(raw for name, raw, _ in binders.parts if name == part)
    mesh = FLVER.from_bytes(raw)
    diffuses = {texture_stem(t.path) for m in mesh.meshes for t in m.material.textures
                if t.texture_type == 'g_Diffuse' and t.path}
    textures = {t.stem.lower():t for p in binders.tpfs for t in p.textures}
    images, overrides = {}, {}
    for name in sorted(diffuses):
        if name not in textures:
            raise ValueError(f'{part}: missing hair diffuse {name}')
        image, _ = T.decode_dds(bytes(textures[name].data))
        image = image.copy()
        image[...,:3] = np.rint(image[...,:3].astype(np.float64)*np.array(appearance['rgb'])/255).astype(np.uint8)
        alias = f'npc{appearance["entity"]}_{name}'
        images[alias] = image
        overrides[name] = alias
    binders.texture_images = {**getattr(binders,'texture_images',{}), **images}
    binders.part_diffuse_overrides = {**getattr(binders,'part_diffuse_overrides',{}), part:overrides}
    return sorted(overrides.values())
