"""Export original water meshes omitted by the ordinary diffuse material path: they have a normal map and no colour.

DSW1 is an optional companion: original placement/normals/UV/vertex colors/draw groups,
one source normal texture. Surface appearance/flow are explicitly runtime approximations.

With `--collision` a surface keeps only what can be seen from the map's floors through its fog, cut into cells: the
runtime draws and lights the cells in view, and the lake under Ash Lake's tree is 1.5 km wide.
"""
from pathlib import Path, PureWindowsPath
import argparse
import hashlib
import json
import struct
import zlib
import numpy as np
from . import coords, formats as F, textures as T
from .flver_import import load_model
from .gamedir import detect_game, find_map_sources
from .material_source import material_paths
from .materials import MaterialKey, MeshMaterialInfo, texture_stem
from .pipeline import _draw_groups

HEADER = struct.Struct('<IHH6I')
PATCH = struct.Struct('<16sII6f4I')
VERTEX = struct.Struct('<8f4B')
MAGIC = F.fourcc('DSW1')


SEEN_FROM = 56.0  # metres: the longest drawing distance (45), the camera behind the player, and a jump
CELLS = (16.0, 24.0, 32.0, 48.0, 64.0, 96.0, 128.0)
MAX_PATCHES, MAX_VERTICES, MAX_INDICES = 128, 6144, 32768  # visuals/water_file.h
SHADER = "frpg_water_reflect"  # the one water shader the game's maps use; the lava left in the files has another


def water_mtds(game_dir):
    """The material files drawn with the water shader: a river need not have the word in its name (KB 225)."""
    from soulstruct.base.models.mtd import MTD, MTDBND
    shaders = {}
    for path in material_paths(Path(game_dir)):  # the patch comes last and counts
        for entry in MTDBND.from_path(path).entries:
            shaders[PureWindowsPath(entry.name).name.lower()] = PureWindowsPath(entry.to_binary_file(MTD).shader_path).stem.lower()
    return frozenset(name for name, shader in shaders.items() if shader == SHADER)


def is_water(path, textures, mtds):
    return PureWindowsPath(path).name.lower() in mtds and bool(textures.get('g_Bumpmap')) and not textures.get('g_Diffuse')


def water_material(mtds):
    def classify(path, textures, cull, uv_count):
        if not is_water(path, textures, mtds):
            return MeshMaterialInfo(None, 'not a water mesh')
        return MeshMaterialInfo(MaterialKey(F.MAT_LIT, F.BLEND_ALPHA, 1, F.PASS_TRANSPARENT,
                                            textures['g_Bumpmap'], '', '', path))
    return classify


def floor_points(collision, step=6.0):
    """Points of every surface somebody can stand on, no farther apart than `step`."""
    c = F.read_collision(collision.read_bytes())
    vertices = np.frombuffer(c.section('CVTX')[0], '<f4').reshape(-1, 3).astype(float)
    t = vertices[np.array([row[:3] for row in c.section('CTRI', F.COLL_TRIANGLE)], int)]
    n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
    t = t[n[:, 1] > 0.5 * np.maximum(np.linalg.norm(n, axis=1), 1e-9)]
    points = [t.reshape(-1, 3)]
    size = np.ceil(np.linalg.norm(t - np.roll(t, 1, axis=1), axis=2).max(1) / step).astype(int)
    for k in np.unique(size[size > 1]):
        w = np.array([(i / k, j / k, 1 - (i + j) / k) for i in range(k + 1) for j in range(k + 1 - i)])
        points.append(np.einsum('wa,tac->twc', w, t[size == k]).reshape(-1, 3))
    return np.concatenate(points)


def seen(position, triangles, tree, reach=SEEN_FROM, step=8.0):
    """Which triangles have a point within `reach` of a floor."""
    t = position[triangles]
    size = np.maximum(np.ceil(np.linalg.norm(t - np.roll(t, 1, axis=1), axis=2).max(1) / step).astype(int), 1)
    keep = np.zeros(len(t), bool)
    for k in np.unique(size):
        w = np.array([(i / k, j / k, 1 - (i + j) / k) for i in range(k + 1) for j in range(k + 1 - i)])
        points = np.einsum('wa,tac->twc', w, t[size == k])
        keep[size == k] = (tree.query(points.reshape(-1, 3), distance_upper_bound=reach)[0] < reach).reshape(len(points), -1).any(1)
    return keep


def cut(meshes, cell):
    """(mesh, its triangles in one square cell) for all of them; a mesh smaller than a cell stays whole."""
    out = []
    for m in meshes:
        p, t = m['position'], m['triangles']
        extent = np.ptp(p[np.unique(t)][:, [0, 2]], axis=0) if len(t) else np.zeros(2)
        if extent.max() <= cell:
            out += [(m, t)] if len(t) else []
            continue
        key = np.floor(p[t].mean(1)[:, [0, 2]] / cell).astype(int)
        out += [(m, t[(key == k).all(1)]) for k in np.unique(key, axis=0)]
    return out


def convert(game_dir, map_id, output, tex3ds, cache, collision=None):
    from soulstruct.flver import FLVER
    from soulstruct.darksouls1r.maps import MSB
    source=find_map_sources(detect_game(game_dir),map_id)
    msb=MSB.from_path(source.msb)
    vertices=[];indices=[];patches=[];notes=[];hashes={}
    models={};meshes=[];mtds=water_mtds(source.map_dir.parents[1])
    for part in msb.map_pieces:
        if not part.model:continue
        name=part.model.name
        if name not in models:
            path=source.flvers.get(name)
            if path is None:continue
            flver=FLVER.from_path(path)
            expected=sum(is_water(m.material.mat_def_path,{t.texture_type:texture_stem(t.path) for t in m.material.textures if t.path},mtds) for m in flver.meshes)
            if not expected:
                models[name]=None;continue
            hashes[str(path.relative_to(game_dir))]=hashlib.sha256(path.read_bytes()).hexdigest()
            models[name]=load_model(flver,name,material_classifier=water_material(mtds))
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
            meshes.append(dict(part=part,model=name,mesh=mesh.mesh_index,key=mesh.material.key,position=position,normal=normal,uv=uv,
                               colors=np.rint(np.clip(mesh.colors,0,1)*255).astype(np.uint8),triangles=mesh.triangles.reshape(-1,3).astype(int)))
    normal_maps=sorted({m['key'].diffuse for m in meshes})
    if len(normal_maps)>1:raise ValueError(f'more than one water normal map: {normal_maps}')
    whole=[(m,m['triangles']) for m in meshes]
    if collision is not None and meshes:
        from scipy.spatial import cKDTree
        tree=cKDTree(floor_points(collision))
        for m in meshes:m['triangles']=m['triangles'][seen(m['position'],m['triangles'],tree)]
        for cell in CELLS:
            whole=cut(meshes,cell)
            if len(whole)<=MAX_PATCHES and sum(len(np.unique(t)) for _,t in whole)<=MAX_VERTICES:break
    for m,triangles in whole:
        # A whole mesh keeps its vertices as they are; a cell takes only its own.
        used=np.arange(len(m['position'])) if triangles is m['triangles'] and collision is None else np.unique(triangles)
        position,colors=m['position'][used],m['colors'][used]
        if len(vertices)+len(position)>MAX_VERTICES:raise ValueError('water vertex budget exceeded')
        start=len(indices);base=len(vertices)
        for p,n,t,c in zip(position,m['normal'][used],m['uv'][used],colors):vertices.append(VERTEX.pack(*p,*n,*t,*c))
        indices.extend(int(i)+base for i in np.searchsorted(used,triangles).reshape(-1))
        mn=position.min(0);mx=position.max(0)
        patches.append(PATCH.pack(m['part'].name.encode('ascii')[:15],start,len(indices)-start,*mn,*mx,*_draw_groups(m['part'])))
        notes.append(dict(part=m['part'].name,model=m['model'],mesh=m['mesh'],mtd=m['key'].mtd,
                          vertices=len(position),triangles=len(triangles),bounds=[mn.tolist(),mx.tolist()]))
    if collision is not None and not vertices:return None
    if not vertices or len(patches)>MAX_PATCHES or len(indices)>MAX_INDICES:raise ValueError('missing or oversized water data')
    payload=b''.join(patches)+b''.join(vertices)+struct.pack(f'<{len(indices)}H',*indices)
    header=HEADER.pack(MAGIC,1,HEADER.size,HEADER.size+len(payload),len(vertices),len(indices),len(patches),zlib.crc32(payload),0)
    output.mkdir(parents=True,exist_ok=True)
    (output/'water.dsw').write_bytes(header+payload)
    lib=T.TextureLibrary()
    for p in source.tpf_binders:lib.add_binder(p)
    for p in source.loose_tpfs:lib.add_loose_tpf(p)
    texture=lib.get(normal_maps[0])
    if texture is None:raise ValueError(f'source normal texture missing: {normal_maps[0]}')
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
    p.add_argument('--collision',type=Path,help='the converted collision.dsc: keep what its floors can see, cut into cells')
    p.add_argument('--tex3ds',type=Path,required=True);p.add_argument('--cache',type=Path,required=True)
    a=p.parse_args();r=convert(a.game_dir,a.map,a.out,a.tex3ds,a.cache,a.collision)
    if r is None:
        print('water: none that a floor can see');return
    print(f'water: {len(r["patches"])} source patches, {r["vertices"]} vertices, {r["triangles"]} triangles')

if __name__=='__main__':main()
