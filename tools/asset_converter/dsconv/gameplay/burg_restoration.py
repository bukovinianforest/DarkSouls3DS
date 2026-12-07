"""Reproducible RC3 -> RC3.1 private bundle extension using original DSR resources.

No old clip keys, geometry, textures, other maps or source Lua are regenerated.
The normal character converter supplies checked new clips and original MSB
placements; animation_patch keeps the delivered keys and skeleton unchanged.
"""
from pathlib import Path
import argparse, hashlib, json, shutil
from .. import character as C, formats as F, textures as T
from ..animation_patch import append_animations
from ..gameparam import scan_gameparam
from ..profiles import PROFILES
from . import burg_encounters as B, burg_taurus_route as R
from . import npc_animation_dependencies as D
from . import burg_population as P


def _semantics(container):
    dummies=container.section('DMY1',F.CHAR_DUMMY)
    def dummy(index):return dummies[index] if index>=0 else None
    result={}
    for row in container.section('ATK1',F.CHAR_ATTACK):
        hits=[(dummy(row[10+4*i]),dummy(row[11+4*i]),row[12+4*i],row[13+4*i]) for i in range(row[4])]
        result[row[0]]=(row[:10],hits)
    return result


def extend_model(game, baseline, target, donor_dir, cache, tex3ds, data, model):
    old_blob=baseline.read_bytes();old=F.read_container(old_blob,F.CHAR_MAGIC,F.CHAR_VERSION)
    rows=old.section('INST',F.CHAR_INSTANCE)
    instances=[(r[0].split(b'\0',1)[0].decode(),r[1:4],r[4],r[5:9],r[9],r[10]) for r in rows]
    names={r[0] for r in instances}
    for a in data['actors']:
        if a['model']==model and a['msb_part'] not in names:
            instances.append((a['msb_part'],a['position_runtime'],a['yaw_runtime_rad'],a['draw_groups'],a['source_entity'],a['display_mask']))
            names.add(a['msb_part'])
    previous={r[0] for r in old.section('ANIM',F.CHAR_ANIM)}
    required=D.required_clips(data,model)|{c for a in data['actors'] if a['model']==model for c in a['attacks']}
    tables,_=scan_gameparam(game)
    variations={int(tables['NpcParam'].rows[a['npc_param']]['behaviorVariationId']) for a in data['actors'] if a['model']==model}
    if len(variations)!=1:raise ValueError('mixed source behavior variations')
    combat=dict(behavior_variation=variations.pop(),behavior_rows=tables['BehaviorParam'].rows,atk_rows=tables['AtkParam_Npc'].rows)
    converter=T.Tex3dsConverter(tex3ds,cache/'textures',4)
    result=C.convert_character(game/'chr',model,instances,donor_dir,converter,PROFILES['low'],tuple(sorted(previous|required)),combat=combat)
    donor=F.read_container((donor_dir/f'{model}.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in ('INFO','BONE','TEXT','MATL','SBAT','VDAT','HITV','BDV1'):
        if old.section(tag)!=donor.section(tag):raise ValueError(f'{model}: unrelated source surface/skeleton changed: {tag}')
    before,after=_semantics(old),_semantics(donor)
    for judge,value in before.items():
        if after.get(judge)!=value:raise ValueError(f'{model}: existing source combat binding {judge} changed')
    added=tuple(sorted(required-previous))
    extended=F.read_container(append_animations(old_blob,(donor_dir/f'{model}.dsa').read_bytes(),added),F.CHAR_MAGIC,F.CHAR_VERSION)
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in extended.sections:
        payload,count=(donor if tag in ('INST','DMY1','ATK1') else extended).section(tag)
        writer.add_section(tag,payload,count)
    blob=writer.build();target.chmod(0o644);target.write_bytes(blob)
    dependencies=D.validate(data,model,blob)
    return dict(added_clips=added,instances=[r[0] for r in instances],animation_dependencies=dependencies,
                original_keys_prefix_preserved=True,old_combat_semantics_preserved=True,
                base_sha256=hashlib.sha256(old_blob).hexdigest(),sha256=hashlib.sha256(blob).hexdigest(),stats=result.stats)


def convert(game, baseline, output, cache, tex3ds, baseline_manifest):
    if output.exists():raise ValueError('output must be a new isolated directory')
    if output.resolve().is_relative_to(baseline.resolve()):raise ValueError('output inside immutable baseline')
    manifest=json.loads(baseline_manifest.read_text())
    output.mkdir(parents=True);stage=output/'staging';stage.mkdir()
    for row in manifest['files']:
        path=Path(row['path'])
        if path.is_absolute() or '..' in path.parts:raise ValueError('unsafe manifest path')
        source=baseline/path
        if hashlib.sha256(source.read_bytes()).hexdigest()!=row['sha256']:raise ValueError(f'changed RC3 asset {path}')
        target=stage/path;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(source,target)
    data=B.extract(game,output/'source')
    collision=R.rebind(game,baseline/'maps'/B.MAP/'collision.dsc',output/'collision')
    for name in ('collision.dsc','collision.bvh'):
        target=stage/'maps'/B.MAP/name;target.chmod(0o644);shutil.copyfile(output/'collision'/name,target)
    report={}
    for model in ('c2500','c2540','c2550'):
        relative=Path('maps')/B.MAP/'chars'/model/f'{model}.dsa'
        report[model]=extend_model(game,baseline/relative,stage/relative,output/'donors'/model,cache,tex3ds,data,model)
    files=[]
    for path in sorted(stage.rglob('*')):
        if path.is_file():
            blob=path.read_bytes();files.append(dict(path=path.relative_to(stage).as_posix(),bytes=len(blob),sha1=hashlib.sha1(blob).hexdigest(),sha256=hashlib.sha256(blob).hexdigest()))
    dataset=hashlib.sha1(''.join(f'{r["path"]} {r["sha1"]}\n' for r in files).encode()).hexdigest()
    bundle=output/dataset[:16];stage.rename(bundle)
    population=P.inventory(game,bundle,data)
    (output/'population-coverage.json').write_text(json.dumps(population,indent=2,default=str)+'\n')
    old={r['path']:r['sha256'] for r in manifest['files']}
    result=dict(bundle=dataset[:16],dataset_sha1=dataset,bundle_root_absolute=str(bundle.resolve()),count=len(files),files=files,
                changed_files=[r['path'] for r in files if old.get(r['path'])!=r['sha256']],
                source_population=len(data['actors']),models=report,collision=collision,source_inputs=data['sources'],
                population_coverage={k:v for k,v in population.items() if k not in ('placements','sources')})
    (output/'conversion-manifest.json').write_text(json.dumps(result,indent=2,default=str)+'\n')
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for flag in ('game','baseline','output','cache','tex3ds','baseline-manifest'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();r=convert(a.game,a.baseline,a.output,a.cache,a.tex3ds,a.baseline_manifest)
    print(json.dumps({k:r[k] for k in ('bundle','dataset_sha1','bundle_root_absolute','changed_files','count')},indent=2))


if __name__=='__main__':main()
