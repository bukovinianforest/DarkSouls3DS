from pathlib import Path
import pytest
from dsconv.gameplay.world_interactions import extract, header
from dsconv.gameplay import event_data as E
from dsconv.gameplay.sources import Sources
from dsconv.animated_objects import load_object_binders, dummy_frame, find_open_clip


def test_original_map_qualified_objects(game_dir):
    data = extract(game_dir)
    assert len(data['doors']) == 32 and len(data['ladders']) == 15
    by = {(x['map_id'], x['part']): x for x in data['doors']}
    door = by[1001, 'o1305_01']
    assert (door['entity'],door['param'],door['requirement_type'],door['requirement'],door['alternate_type'],door['alternate']) == (1011315,1305,1,2019,1,2100)
    assert (door['opened_flag'],door['msb_flag'],door['player_animation']) == (11010191,61010504,7110)
    assert by[1001,'o1318_01']['family']=='Event'
    assert by[1001,'o1314_0000']['requirement_type']==2
    assert by[1801,'o8540_0005']['requirement_type']==2
    assert header(data)==(Path(__file__).parents[2]/'src/gameplay/progression/world_interaction_source_tables.h').read_text()
    assert len({(x['map_id'],x['entity']) for x in data['ladders']})==15
    assert {x['entity']:x['requires_flag'] for x in data['ladders'] if x['requires_flag']}=={1811141:11810900,1011149:11010100}


def test_original_kick_down_event_and_frames(game_dir):
    src=Sources.open(game_dir)
    ev=E.load_script(src,'event/m10_01_00_00.emevd.dcx','m10_01_00_00')
    calls=ev.event(11010100).calls
    prompt,=E.find(calls,'ActionButton')
    assert (prompt.args['anchor_entity'],prompt.args['dummy_id'],prompt.args['max_distance'],prompt.args['facing_angle'])==(1011149,194,1.5,60)
    move,=E.find(calls,'Move')
    assert (move.args['destination'],move.args['dummy_id'],move.args['short_move'])==(1011149,192,True)
    force=E.find(calls,'ForceAnimation')
    assert any(c.args.get('animation_id')==8005 for c in force)
    assert any(c.args.get('entity')==1011149 and c.args['animation_id']==0 and c.args['wait_for_completion'] for c in force)
    wait,=E.find(calls,'Wait');assert wait.args['seconds']==.5
    flag,=E.find(calls,'EnableFlag',flag=11010100)
    register=E.find(calls,'RegisterLadder')[-1]
    assert flag.line<move.line<wait.line<register.line
    binders=load_object_binders(game_dir/'obj','o1208')
    for ident in (192,194):
        point,facing=dummy_frame(binders,ident)
        assert len(point)==len(facing)==3 and point[1]==pytest.approx(10,abs=.11)
    with pytest.raises(ValueError,match='not unique'):dummy_frame(binders,999999)
    generic,clips=find_open_clip(binders.anibnd)
    assert generic is None and clips[0]['duration']==2 and clips[0]['start_m']==.033
    # The source event selects clip0 explicitly. Do not relax all door heuristics.
    assert clips[0]['move_m']==pytest.approx(5.033,abs=.002)
