from pathlib import Path
from types import SimpleNamespace
import pytest
from dsconv import formats as F
from dsconv.gameplay.critical_resources import append_motions,bind_alignment_dummy
from dsconv.gameplay.critical_attacks import extract,header,receiver_motions


def character(ident=0,bone_name='static-root'):
    w=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    bone=F.CHAR_BONE.pack(-1,-1,1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,0,0,0,1,F.fixed_str(bone_name,24))
    w.add_section('BONE',bone,1)
    w.add_section('ANIM',F.CHAR_ANIM.pack(ident,2,0,30,1/30,.01,0,0,1,F.fixed_str('source.hkx',16)),1)
    w.add_section('KEYS',bytes(F.ANIM_KEY.size*2),2)
    w.add_section('EVNT',F.TAE_EVENT.pack(304,0,1/30,8,0,b'\0'*16),1)
    w.add_section('RMIX',F.CHAR_ROOT_MOTION.pack(0,2),1)
    w.add_section('RMOT',F.ROOT_MOTION_SAMPLE.pack(0,0,0,0)+F.ROOT_MOTION_SAMPLE.pack(0,0,1,0),2)
    w.add_section('VDAT',b'preserved-original-mesh',1)
    return w.build()


def test_append_preserves_original_sections_and_offsets():
    baseline=character();extra=character(233400)
    result=append_motions(baseline,extra)
    old=F.read_container(baseline,F.CHAR_MAGIC,F.CHAR_VERSION)
    data=F.read_container(result,F.CHAR_MAGIC,F.CHAR_VERSION)
    assert data.section('VDAT')==old.section('VDAT')
    assert data.section('BONE')==old.section('BONE')
    assert data.section('ANIM')[0].startswith(old.section('ANIM')[0])
    assert data.section('KEYS')[0].startswith(old.section('KEYS')[0])
    assert data.section('ANIM',F.CHAR_ANIM)[1][6:9]==(F.ANIM_KEY.size*2,1,1)
    assert data.section('RMIX',F.CHAR_ROOT_MOTION)==[(0,2),(2,2)]
    assert result==append_motions(baseline,extra)


def test_append_fails_closed():
    with pytest.raises(ValueError,match='existing clip'):append_motions(character(),character())
    with pytest.raises(ValueError,match='skeleton'):append_motions(character(),character(233400,'different-root'))
    with pytest.raises(ValueError,match='dummy'):append_motions(character(),character(233400),extra_dummies=(230,))


def test_source_alignment_root_not_missing_attachment():
    root=SimpleNamespace(name='static-root',parent_bone_index=-1)
    dummy=SimpleNamespace(reference_id=230,parent_bone_index=0,attach_bone_index=-1,translate=[0,0,-.58857011795])
    original=character();data=bind_alignment_dummy(original,SimpleNamespace(bones=[root],dummies=[dummy]))
    row=F.read_container(data,F.CHAR_MAGIC,F.CHAR_VERSION).section('DMY1',F.CHAR_DUMMY)[0]
    assert row[:2]==(230,0)
    assert row[2:]==pytest.approx((0,0,.58857011795))
    assert data==bind_alignment_dummy(data,SimpleNamespace(bones=[root],dummies=[dummy]))
    dummy.attach_bone_index=0
    with pytest.raises(ValueError,match='ownership'):bind_alignment_dummy(original,SimpleNamespace(bones=[root],dummies=[dummy]))


def test_receivers_do_not_change_boss_bindings():
    assert receiver_motions('c2500',(0,2000,12000))==(0,2000,12000,2500,12500,2100,12100,2510,12510)
    assert receiver_motions('c2792',(0,3000))==(0,3000,2500,2100,2510)
    assert receiver_motions('c2280',(0,3000))==(0,3000,2500)      # a backstab only
    assert receiver_motions('c3460',(0,3000))==(0,3000,2500,2100) # parried, never riposted
    for thrown_by_nobody in ('c2250','c2791','c3491','c3501','n6024'):
        assert receiver_motions(thrown_by_nobody,(0,3000))==(0,3000)


def test_local_source_critical_identity(game_dir):
    data=extract(game_dir)
    assert len(data['throws'])==36 and len(data['ripostes'])==31
    assert {r['id']:r['DefChrId'] for r in data['throws']}=={1:0,13300:3330}|{10000+m:m for m in CA.BACKSTAB_MODELS if m not in (0,3330)}
    boar=next(r for r in data['throws'] if r['id']==13460)
    assert (boar['defSorbDmyId'],boar['atkSorbDmyId'],boar['isSkipSphereCast'])==(230,0,1)
    # Pre-stage-1 attacks, plus (task 11) the backstab attacks of every enabled class weapon.
    from dsconv.gameplay import weapon_class_source as WCS
    from dsconv.gameplay.critical_attacks import critical_weapons
    new={a for w in critical_weapons() for c in WCS.CRITICALS.get(w,()) if c.logical==3400 for a in c.attacks}
    assert {m['attack'] for m in data['motions']}=={2300500,2301500,2000500,2800500}|new
    assert all(m['physical_correction']==200 and m['critical_rate']==0 and m['stamina']==20
               for m in data['motions'] if m['weapon'] in (201000,202000,203000,211000))
    target=Path(__file__).parents[2]/'src/gameplay/combat/critical_source_tables.h'
    assert target.read_text()==header(data)


# --- Task 10b: two-hit backstabs/ripostes (axes, hammers, ultra greatswords; KB gameplay_semantics 69). ---
import struct
from dsconv.gameplay import critical_attacks as CA


class _E:
    def __init__(self, start, end, channel, index, judge):
        self.type, self.start, self.end, self.params = 304, start, end, struct.pack('<Hhi', channel, index, judge) + bytes(8)


def test_critical_hits_accepts_only_reviewed_forms():
    one = [_E(.83, .93, 240, 0, 500)]
    assert CA.critical_hits(one, 500) == one
    two = [_E(2.4, 2.47, 240, 0, 501), _E(.9, .97, 240, 0, 500)]
    assert [struct.unpack_from('<Hhi', e.params)[2] for e in CA.critical_hits(two, 500)] == [500, 501]
    # a26_3201's second event has first byte 0, not 240: forwarded by the TAE304 handler (0x33f320)
    # to protected code whose meaning is unknown -> recorded gap, not shipped.
    assert CA.critical_hits([_E(.83, .9, 240, 0, 510), _E(3.33, 3.4, 0, 0, 511)], 510) is None
    for bad in ([_E(.9, 1, 240, 0, 500), _E(2.4, 2.5, 240, 0, 502)],                 # not judge+1
                [_E(.9, 1, 240, 0, 501), _E(2.4, 2.5, 240, 0, 500)],                 # wrong order
                [_E(.9, 1, 240, 0, 500), _E(2.4, 2.5, 240, 1, 501)],                 # index 1
                [_E(.9, 1, 240, 0, 500), _E(.95, 1.1, 240, 0, 501)],                 # overlapping
                [_E(.9, 1, 240, 0, 500), _E(2.4, 2.5, 240, 0, 501), _E(3, 3.1, 240, 0, 502)],
                [_E(.9, 1, 241, 0, 500)], [], [_E(.9, 1, 240, 0, 510)]):
        with pytest.raises(ValueError):
            CA.critical_hits(bad, 500)


def test_axe_backstab_two_hits(game_dir):
    """Battle Axe 701000: a33_3400 (a30_3400 imports it) has TAE304 (240,0,500) at 0.9 s and
    (240,0,501) at 2.4 s -> BehaviorParam_PC 103000500/103000501 -> AtkParam_Pc 3000500/3000501
    (physical correction 60 then 191, stamina 5 then 15). One row per hit, hit 0 first."""
    from dsconv.gameparam import scan_gameparam
    tables, _ = scan_gameparam(game_dir)
    bnd = CA.player_anibnd(game_dir)
    stab = CA.weapon_critical(tables, bnd, 701000, 3400, 500)
    assert [(r['hit'], r['clip'], r['judge'], r['behavior'], r['attack'], r['stamina'], r['physical_correction'])
            for r in stab] == [(0, 333400, 500, 103000500, 3000500, 5, 60), (1, 333400, 501, 103000501, 3000501, 15, 191)]
    assert (stab[0]['start'], stab[1]['start']) == (pytest.approx(27 / 30), pytest.approx(72 / 30))
    rip = CA.weapon_critical(tables, bnd, 701000, 3201, 510)
    assert [(r['hit'], r['judge'], r['attack'], r['physical_correction']) for r in rip] == \
        [(0, 510, 3000510, 60), (1, 511, 3000511, 240)]
    # Zweihander: backstab ships two hits; a26_3201's second event (0,0,511) stays a gap.
    assert [r['hit'] for r in CA.weapon_critical(tables, bnd, 350000, 3400, 500)] == [0, 1]
    assert CA.weapon_critical(tables, bnd, 350000, 3201, 510) is None
    # Every stage-1 critical weapon: generator output for all CLASS_GROUPS weapons with CRITICALS.
    from dsconv.gameplay import weapon_class_source as WCS
    for wid in CA.critical_weapons(tuple(WCS.CLASS_GROUPS)):
        for logical, judge in WCS.CRITICAL_CLIPS.items():
            rows = CA.weapon_critical(tables, bnd, wid, logical, judge)
            known, = [c for c in WCS.CRITICALS[wid] if c.logical == logical] if wid in WCS.CRITICALS else [None]
            if rows is None:
                assert logical == 3201 and known.clip == 263201, wid
                continue
            assert [r['hit'] for r in rows] == list(range(len(rows)))
            if known:
                assert tuple(r['judge'] for r in rows) == known.judges and tuple(r['attack'] for r in rows) == known.attacks


def test_two_hit_rows_and_gaps_in_extract(game_dir):
    """extract(): the header holds only ENABLED_GROUPS weapons (hit 1 only for reviewed two-hit criticals), and the
    critical JSON and header regenerate byte for byte from fresh inputs, every object's keys sorted at
    every nesting level."""
    import json
    data = extract(game_dir)
    # Task 11: a hit-1 row exists only for an enabled weapon whose critical has two TAE304 judges
    # (weapon_class_source.CRITICALS), right after its hit-0 row with the same weapon and clip.
    from dsconv.gameplay import weapon_class_source as WCS
    for rows, logical in ((data['motions'], 3400), (data['riposte_motions'], 3201)):
        for i, m in enumerate(rows):
            two = any(c.logical == logical and len(c.judges) == 2 for c in WCS.CRITICALS.get(m['weapon'], ()))
            if m['hit'] == 1:
                assert two and i and (rows[i - 1]['weapon'], rows[i - 1]['clip'], rows[i - 1]['hit']) == (m['weapon'], m['clip'], 0)
            else:
                assert m['hit'] == 0
                assert (i + 1 < len(rows) and rows[i + 1]['hit'] == 1) == two
    # The only recorded gap: a26_3201's second TAE304 form (first byte 0) of the enabled Ultra
    # Greatswords (Task 10b ruling, not shipped: those weapons have no riposte row).
    from dsconv.gameplay.critical_attacks import critical_weapons
    a26 = [w for w in critical_weapons() if any(c.clip == 263201 for c in WCS.CRITICALS.get(w, ()))]
    assert [(g['weapon'], g['logical_clip']) for g in data['critical_gaps']] == [(w, 3201) for w in a26]
    assert not {m['weapon'] for m in data['riposte_motions']} & set(a26)
    text, head = CA.dump_json(data), header(data)
    again = extract(game_dir)                      # a second, independent read of the game files
    assert again is not data and CA.dump_json(again) == text and header(again) == head and text.endswith('\n')

    def sorted_everywhere(value):
        if isinstance(value, dict):
            return list(value) == sorted(value) and all(sorted_everywhere(v) for v in value.values())
        if isinstance(value, list):
            return all(sorted_everywhere(v) for v in value)
        return True
    assert sorted_everywhere(json.loads(text))
    nested = {'b': [{'z': 1, 'a': {'y': 2, 'c': 3}}], 'a': 0}
    assert sorted_everywhere(json.loads(CA.dump_json(nested))) and not sorted_everywhere(nested)
