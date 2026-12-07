"""Real GameApp startup guard; the C++ target substitutes graphics/services only.

Usage: python test_gameapp_startup.py --binary .../gameapp_burg_tests --out ...
No game, emulator, physical network or agent is launched by this HOST test.
"""
import argparse,json,os,secrets,subprocess
from pathlib import Path

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--binary',type=Path,required=True);parser.add_argument('--out',type=Path,required=True);args=parser.parse_args()
    binary=args.binary.resolve();out=args.out.resolve();out.mkdir(parents=True,exist_ok=True)
    prefix='sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna'
    cases=[('mode40',{},40),('mode39',{'dev_burg_input':'39'},39),('mode0',{'dev_burg_input':'0'},0),
           ('mode41',{'dev_burg_input':'41','start':'52.587907790,17.270478245,118.876403810,0.3436'},41)]
    for value in ('-1','33','34','108','999'):cases.append(('unsupported-'+value,{'dev_burg_input':value},0))
    for mode in range(89,108):
        for map_id in ('m10_01_00_00','m10_02_00_00','m18_01_00_00'):
            cases.append((f'world-{mode}-{map_id}',dict(dev_burg_input=str(mode),map=map_id,start='1,2,3,0',ui='1'),mode))
        for why,change in [('no-fixture',dict(ui='1')),('AI-off',dict(start='1,2,3,0',ui='1',original_ai='0')),('NPC-off',dict(start='1,2,3,0',ui='1',dev_burg_no_npcs='1')),('nonisolated',dict(start='1,2,3,0',ui='1',save_dir='sdmc:/production')),('no-ui',dict(start='1,2,3,0'))]:
            cases.append((f'world-{mode}-{why}',dict(dev_burg_input=str(mode),**change),0))
    for mode in (78,79,80,81,82):
        cases.append((f'equipment-{mode}',dict(dev_burg_input=str(mode),start='1,2,3,0',ui='1'),mode))
        cases.append((f'equipment-no-ui-{mode}',dict(dev_burg_input=str(mode),start='1,2,3,0'),0))
        cases.append((f'equipment-no-fixture-{mode}',dict(dev_burg_input=str(mode),ui='1'),0))
    for mode in range(69,73):
        for map_id in ('m10_01_00_00','m10_02_00_00','m18_01_00_00'):
            cases.append((f'humanity-{mode}-{map_id}',dict(dev_burg_input=str(mode),map=map_id),mode))
    for mode in range(73,78):
        map_id='m10_01_00_00' if mode==74 else 'm10_02_00_00'
        cases.append((f'humanity-death-{mode}',dict(dev_burg_input=str(mode),map=map_id),mode))
        cases.append((f'humanity-death-wrong-map-{mode}',dict(dev_burg_input=str(mode),map='m18_01_00_00'),0))
    for mode in range(69,78):
        for why,change in [('AI-off',dict(original_ai='0')),('NPC-off',dict(dev_burg_no_npcs='1')),('nonisolated',dict(save_dir='sdmc:/production'))]:
            cases.append((f'humanity-{mode}-{why}',dict(dev_burg_input=str(mode),map='m10_01_00_00' if mode<=72 or mode==74 else 'm10_02_00_00',**change),0))
    for map_id in ('m10_01_00_00','m18_01_00_00'):
        cases.append(('critical-'+map_id,dict(dev_burg_input='44',map=map_id,start='1,2,3,0'),44))
    cases.append(('plunge51',dict(dev_burg_input='51',start='52.587907790,17.270478245,118.876403810,0.3436'),51))
    for map_id in ('m10_01_00_00','m10_02_00_00'):
        cases.append(('residency52-'+map_id,dict(dev_burg_input='52',map=map_id,start='-49.2,-33.6,11.6,0'),52))
    for name,change in [('missing-start',{}),('AI-off',dict(start='1,2,3,0',original_ai='0')),('wrong-map',dict(start='1,2,3,0',map='m18_01_00_00')),('NPC-off',dict(start='1,2,3,0',dev_burg_no_npcs='1'))]:
        cases.append(('residency52-'+name,dict(dev_burg_input='52',**change),0))
    for mode in (53,54):
        cases.append(('plunge-phase21-'+str(mode),dict(dev_burg_input=str(mode),start='52.587907790,17.270478245,118.876403810,0.3436'),mode))
        cases.append(('plunge-phase21-missing-start-'+str(mode),dict(dev_burg_input=str(mode)),0))
    for mode in range(45,51):
        cases.append(('combat-phase2-'+str(mode),dict(dev_burg_input=str(mode),map='m10_01_00_00',start='1,2,3,0'),mode))
        cases.append(('combat-phase2-no-fixture-'+str(mode),dict(dev_burg_input=str(mode)),0))
    cases.append(('critical-missing-fixture',dict(dev_burg_input='44'),0))
    for mode in list(range(55,68))+list(range(83,89)):
        for map_id in ('m10_01_00_00','m18_01_00_00'):
            cases.append((f'moveset-{mode}-{map_id}',dict(dev_burg_input=str(mode),map=map_id,start='1,2,3,0'),mode))
        for why,change in [('no-fixture',{}),('AI-off',dict(start='1,2,3,0',original_ai='0')),('wrong-map',dict(start='1,2,3,0',map='m10_02_00_00')),('NPC-off',dict(start='1,2,3,0',dev_burg_no_npcs='1'))]:
            cases.append((f'moveset-{mode}-{why}',dict(dev_burg_input=str(mode),**change),0))
    cases.append(('death-retry68',dict(dev_burg_input='68'),68))
    cases.append(('death-retry68-no-fixture',dict(dev_burg_input='68',start='1,2,3,0'),0))
    for name,change in [('wrong-map',{'map':'m10_02_00_00'}),('AI-off',{'original_ai':'0'}),
                        ('NPC-off',{'dev_burg_no_npcs':'1'}),('nonisolated',{'save_dir':'sdmc:/production'}),
                        ('free-camera',{'dev_free_camera':'1'}),('other-input',{'dev_crow_input':'1'}),
                        ('route-resume',{'dev_route_resume':'1'}),('encounter-override',{'dev_burg_encounter':'1'})]:
        cases.append(('critical-'+name,dict(dev_burg_input='44',start='1,2,3,0',**change),0))
    for name,change in [('wrong-map',{'map':'m10_02_00_00'}),('AI-off',{'original_ai':'0'}),('NPC-off',{'dev_burg_no_npcs':'1'}),('start-fixture',{'start':'1,2,3,0'}),('start-cell',{'dev_start_cell':'1'}),('nonisolated',{'save_dir':'sdmc:/production'}),('path-escape',{'save_dir':prefix+'/saves/../production'}),('bench',{'bench':'1'}),('other-input',{'dev_firelink_input':'1'})]:cases.append((name,change,0))
    for name,change in [('wrong-map',{'map':'m10_02_00_00'}),('AI-off',{'original_ai':'0'}),('NPC-off',{'dev_burg_no_npcs':'1'}),('free-camera',{'dev_free_camera':'1'}),('nonisolated',{'save_dir':'sdmc:/production'}),('other-input',{'dev_crow_input':'1'}),('start-cell',{'dev_start_cell':'1'})]:
        cases.append(('tower-'+name,dict(dev_burg_input='41',start='52.587907790,17.270478245,118.876403810,0.3436',**change),0))
    cases.append(('tower-missing-initial-fixture',{'dev_burg_input':'41'},0))
    cases.append(('mode42',{'dev_burg_input':'42','start':'52.587907790,17.270478245,118.876403810,0.3436'},42))
    for name,change in [('wrong-map',{'map':'m10_02_00_00'}),('AI-off',{'original_ai':'0'}),('NPC-off',{'dev_burg_no_npcs':'1'}),('free-camera',{'dev_free_camera':'1'}),('nonisolated',{'save_dir':'sdmc:/production'}),('other-input',{'dev_crow_input':'1'}),('start-cell',{'dev_start_cell':'1'}),('encounter-override',{'dev_burg_encounter':'1'}),('pressure-override',{'dev_pressure_npcs':'1'})]:
        cases.append(('victory-'+name,dict(dev_burg_input='42',start='52.587907790,17.270478245,118.876403810,0.3436',**change),0))
    cases.append(('victory-missing-initial-fixture',{'dev_burg_input':'42'},0))
    cases.append(('mode43',{'dev_burg_input':'43'},43))
    for name,change in [('start-fixture',{'start':'1,2,3,0'}),('wrong-map',{'map':'m10_02_00_00'}),('AI-off',{'original_ai':'0'}),('NPC-off',{'dev_burg_no_npcs':'1'}),('other-input',{'dev_crow_input':'1'}),('nonisolated',{'save_dir':'sdmc:/production'})]:
        cases.append(('world-victory-'+name,dict(dev_burg_input='43',**change),0))
    results=[]
    for name,change,expected in cases:
        sandbox=out/name;sandbox.mkdir(exist_ok=True);romfs=sandbox/'romfs:';romfs.mkdir(exist_ok=True)
        cfg=dict(map='m10_01_00_00',game='1',original_ai='1',dev_burg_no_npcs='0',title_screen='0',sound='0',ui='0',csv='0',dev_burg_input='40',data_root=prefix+'/assets/44d6cf261e2042b6',save_dir=prefix+'/saves/m6-c1-host-'+name,log_dir=prefix+'/logs/runs/c1-host-'+name,shutdown_run_id=secrets.token_hex(16))
        cfg.update(change);(romfs/'config.ini').write_text('\n'.join(f'{k}={v}' for k,v in cfg.items())+'\n')
        env=dict(os.environ,DS_EXPECT_BURG_MODE=str(expected))
        behavior='startup-check'
        if 89<=expected<=107:
            fixture=binary.parent/'world_save_fixture';save=sandbox/cfg['save_dir']/'asylum_progress.bin';save.parent.mkdir(parents=True,exist_ok=True)
            map_id=1801 if cfg['map']=='m18_01_00_00' else 1001 if cfg['map']=='m10_01_00_00' else 1002
            setup=subprocess.run([str(fixture),'new',str(save),str(map_id),'2019'],capture_output=True,text=True,timeout=30)
            (sandbox/'fixture.log').write_text(setup.stdout+setup.stderr);assert setup.returncode==0,name
            behavior='startup-world-check'
        result=subprocess.run([str(binary),cfg['data_root'],'unused',str(sandbox/'trace.csv'),'30',behavior],cwd=sandbox,env=env,capture_output=True,text=True,timeout=30)
        (sandbox/'stdout.log').write_text(result.stdout+result.stderr)
        assert result.returncode==0,(name,result.returncode,result.stdout,result.stderr)
        assert f'ACTUAL_GAMEAPP_STARTUP mode={expected} ' in result.stdout,name
        if 89<=expected<=95:assert 'ACTUAL_WORLD_INITIAL_SAVE ' in result.stdout and 'key2019=1 loaded=1 enabled=1' in result.stdout,name
        game_log=(sandbox/cfg['log_dir']/'ds3ds.log').read_text()
        if expected==0 and cfg['dev_burg_input']!='0':assert 'dev_burg_input rejected: requested=' in game_log,name
        assert '0 rejected, 0 discarded' in game_log,name
        results.append(dict(name=name,mode=int(cfg['dev_burg_input']),effective=expected,returncode=result.returncode,log=str(sandbox/cfg['log_dir']/'ds3ds.log')))
    (out/'results.json').write_text(json.dumps(results,indent=2)+'\n');print(f'Actual GameApp startup: {len(results)} cases PASS; source configs, persistent rejection logs and writer trailers preserved')

if __name__=='__main__':main()
