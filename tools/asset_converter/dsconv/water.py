"""Export original [We] water meshes omitted by the ordinary diffuse material path.

DSW1 is an optional companion: original placement/normals/UV/vertex colors/draw groups,
one source normal texture. Surface appearance/flow are explicitly runtime approximations.
"""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import zlib
import numpy as np
from . import coords, formats as F, textures as T
from .flver_import import load_model
from .gamedir import detect_game, find_map_sources
from .materials import MaterialKey, MeshMaterialInfo
from .pipeline import _draw_groups

HEADER = struct.Struct('<IHH6I')
PATCH = struct.Struct('<16sII6f4I')
VERTEX = struct.Struct('<8f4B')
MAGIC = F.fourcc('DSW1')


def water_material(path, textures, cull, uv_count):
    if 'water' not in path.lower() or '[we]' not in path.lower():
        return MeshMaterialInfo(None, 'not a water mesh')
    if textures.get('g_Bumpmap') != 'm19_water':
        raise ValueError(f'unreviewed water normal map: {textures}')
    return MeshMaterialInfo(MaterialKey(F.MAT_LIT, F.BLEND_ALPHA, 1, F.PASS_TRANSPARENT,
                                        'm19_water', '', '', path))


def convert(game_dir, map_id, output, tex3ds, cache):
    from soulstruct.flver import FLVER
    from soulstruct.darksouls1r.maps import MSB
    source=find_map_sources(detect_game(game_dir),map_id)
    msb=MSB.from_path(source.msb)
    vertices=[];indices=[];patches=[];notes=[];hashes={}
    models={}
    for part in msb.map_pieces:
        if not part.model:continue
        name=part.model.name
        if name not in models:
            path=source.flvers.get(name)
            if path is None:continue
            flver=FLVER.from_path(path)
            if not any('water' in m.material.mat_def_path.lower() and '[we]' in m.material.mat_def_path.lower() for m in flver.meshes):
                models[name]=None;continue
            hashes[str(path.relative_to(game_dir))]=hashlib.sha256(path.read_bytes()).hexdigest()
            models[name]=load_model(flver,name,material_classifier=water_material)
            expected=sum('water' in m.material.mat_def_path.lower() and '[we]' in m.material.mat_def_path.lower() for m in flver.meshes)
            if len(models[name].meshes)!=expected:
                raise ValueError(f'{name}: unsupported water mesh layout; refusing partial export')
        model=models[name]
        if model is None:continue
        matrix,translation=coords.msb_matrix(part.translate,part.rotate,part.scale)
        for mesh in model.meshes:
            position=coords.to_runtime_points(mesh.positions,matrix,translation)
            normal=coords.to_runtime_normals(mesh.normals,matrix)
            uv=np.column_stack([mesh.uv0[:,0],1-mesh.uv0[:,1]])
            if not all(np.isfinite(a).all() for a in (position,normal,uv,mesh.colors)):
                raise ValueError('nonfinite water source')
            if len(vertices)+len(position)>4096:raise ValueError('water vertex budget exceeded')
            start=len(indices);base=len(vertices)
            colors=np.rint(np.clip(mesh.colors,0,1)*255).astype(np.uint8)
            for p,n,t,c in zip(position,normal,uv,colors):vertices.append(VERTEX.pack(*p,*n,*t,*c))
            indices.extend(int(i)+base for i in mesh.triangles.reshape(-1))
            mn=position.min(0);mx=position.max(0)
            patches.append(PATCH.pack(part.name.encode('ascii')[:15],start,len(indices)-start,*mn,*mx,*_draw_groups(part)))
            notes.append(dict(part=part.name,model=name,mesh=mesh.mesh_index,mtd=mesh.material.key.mtd,
                              vertices=len(position),triangles=len(mesh.triangles),bounds=[mn.tolist(),mx.tolist()]))
    if not vertices or len(patches)>128 or len(indices)>32768:raise ValueError('missing or oversized water data')
    payload=b''.join(patches)+b''.join(vertices)+struct.pack(f'<{len(indices)}H',*indices)
    header=HEADER.pack(MAGIC,1,HEADER.size,HEADER.size+len(payload),len(vertices),len(indices),len(patches),zlib.crc32(payload),0)
    output.mkdir(parents=True,exist_ok=True)
    (output/'water.dsw').write_bytes(header+payload)
    lib=T.TextureLibrary()
    for p in source.tpf_binders:lib.add_binder(p)
    for p in source.loose_tpfs:lib.add_loose_tpf(p)
    texture=lib.get('m19_water')
    if texture is None:raise ValueError('source m19_water normal texture missing')
    dds=texture.loader();image,fmt=T.decode_dds(dds)
    job=T.TextureJob('water_normal',F.TEX_DIFFUSE,128,128,False,False,'medium',image,
                     T.make_cache_key(texture,'water_normal',128,128,False,False,'medium'))
    T.Tex3dsConverter(tex3ds,cache,1).convert_all([job],output)
    hashes[str(source.msb.relative_to(game_dir))]=hashlib.sha256(source.msb.read_bytes()).hexdigest()
    report=dict(map=map_id,vertices=len(vertices),triangles=len(indices)//3,patches=notes,source_hashes=hashes,
                normal_texture_origin=texture.origin,normal_dds_sha256=hashlib.sha256(dds).hexdigest(),normal_format=fmt,
                approximation='Two scrolling source-normal layers, SH environment tint, Fresnel opacity and fixed-function glints. No refraction/reflection render target or source MTD shader emulation.')
    (output/'water_report.json').write_text(json.dumps(report,sort_keys=True,indent=2)+'\n')
    return report


def main():
    p=argparse.ArgumentParser();p.add_argument('--game-dir',type=Path,required=True)
    p.add_argument('--map',default='m18_01_00_00');p.add_argument('--out',type=Path,required=True)
    p.add_argument('--tex3ds',type=Path,required=True);p.add_argument('--cache',type=Path,required=True)
    a=p.parse_args();r=convert(a.game_dir,a.map,a.out,a.tex3ds,a.cache)
    print(f'water: {len(r["patches"])} source patches, {r["vertices"]} vertices, {r["triangles"]} triangles')

if __name__=='__main__':main()
