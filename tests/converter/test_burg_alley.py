from pathlib import Path
from dsconv.gameplay.burg_alley import extract,header,preserve_object_surface
from dsconv import formats as F

def test_original_ambush_binding(game_dir,tmp_path):
    a=extract(game_dir,tmp_path/'a');b=extract(game_dir,tmp_path/'b')
    assert a==b
    root=Path(__file__).resolve().parents[2]
    assert header(a).encode()==(root/'src/gameplay/progression/burg_ambush_source_tables.h').read_bytes()
    actor,=a['actors'];assert (actor['msb_part'],actor['entity'],actor['npc_param'],actor['think_param'],actor['goal'])==('c2550_0010',1010130,255001,255020,255001)
    e=a['ambush_event'];calls=e['calls']
    assert e['rest']=='RestartOnRest'
    assert any(c['name']=='ThisEventFlagEnabled' for c in calls)
    assert any(c['name']=='Attacked' and c['args']['attacked_entity']==1010130 for c in calls)
    assert any(c['name']=='CharacterInsideRegion' and c['args']['region']==1012170 for c in calls)
    move=next(c for c in calls if c['name']=='Move');assert move['args']['character']==1010130 and move['args']['destination']==1012171 and move['args']['short_move'] is True
    flag=next(c for c in calls if c['name']=='EnableFlag' and c['args']['flag']==61010518)
    force=next(c for c in calls if c['name']=='ForceAnimation' and c['args']['entity']==1011318)
    assert force['args']['animation_id']==2 and force['args']['wait_for_completion'] is True
    assert flag['line']>force['line']
    assert [c['args']['relative_index'] for c in calls if c['name']=='EnableObjectActivation']==[2,3]

def test_surface_extension_preserves_accepted_bytes(tmp_path):
    old=tmp_path/'old';new=tmp_path/'new';old.mkdir();new.mkdir()
    # Synthetic format fixture checks strict refusal of unrelated geometry edits.
    def container(change=False):
        w=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
        for tag in ('INFO','BONE','MATL','SBAT','VDAT','OACT','INST'):w.add_section(tag,b'abcd' if not(change and tag=='VDAT') else b'bad!',1)
        w.add_section('TEXT',b'',0);w.add_section('KEYS',b'0123',1);return w.build()
    (old/'o1318.dsa').write_bytes(container());(new/'o1318.dsa').write_bytes(container())
    preserve_object_surface(old,new);assert (old/'o1318.dsa').read_bytes()==(new/'o1318.dsa').read_bytes()
    (new/'o1318.dsa').write_bytes(container(True))
    import pytest
    with pytest.raises(ValueError,match='VDAT'):preserve_object_surface(old,new)
