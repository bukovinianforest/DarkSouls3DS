import struct
from types import SimpleNamespace

import pytest
from dsconv.gameplay import hearing as H


@pytest.fixture(scope='module')
def source(game_dir):
    return H.extract(game_dir)


def test_tae229_dispatch_and_source_actions(source):
    native = source['native']
    assert native['handler_rva'] == 0x341260
    assert native['player_virtual_offset'] == 0x418
    kinds = {r['id']: (r['base_range'], r['life']) for r in native['types']}
    assert kinds[0] == (0, 0)
    assert kinds[1] == (.5, 2)
    assert kinds[2] == (6, 2)
    assert kinds[4] == (10, 2)
    rows = {r['clip']: r['events'] for r in source['actions']}
    assert [rows[c][0]['stimulus'] for c in (0, 1, 200, 201, 202, 203, 500)] == [0, 0, 1, 1, 1, 1, 2]
    assert rows[2000] == []  # No TAE229 here; not proof of no other producer.
    assert rows[700][0]['stimulus'] == 4
    assert rows[700][0]['start'] == pytest.approx(12/30)
    assert rows[710][0]['start'] == pytest.approx(10/30)
    assert rows[720][0]['start'] == pytest.approx(16/30)
    assert rows[730][0]['start'] == pytest.approx(35/30)
    assert len(source['sources']) == 4
    assert source['status'] == 'PARTIAL_SOURCE_CONTRACT_RUNTIME_NOT_ADMITTED'
    assert source['open']


def test_actual_listener_units_materials_and_decay(source):
    assert [p['think'] for p in source['profiles']] == [120100, 250000]
    for p in source['profiles']:
        assert (p['ear_dist'], p['ear_soundcut_dist'], p['ear_angX'], p['ear_angY'], p['SoundTargetForgetTime']) == (10, 0, 90, 180, 300)
    c = source['native']['constants']
    assert c['ear_divisor'] == 100
    assert c['range_decay_per_manager_tick'] == 0.9900000095367432
    assert c['forget_frame_multiplier'] == 0.03333333507180214
    assert c['effect_percent'] == 0.009999999776482582
    assert c['armor_rate'] == 1.5
    materials = {m['id']:m['ai_volume_rate'] for m in source['materials']}
    assert materials[0] == materials[1] == 1
    assert [materials[i] for i in (19, 20, 21)] == [3, 3, 3]
    assert source['native']['armor_materials'] == [50, 51, 54, 56, 57, 63, 79, 89, 90]


def test_unreviewed_executable_refused(tmp_path):
    p = tmp_path/'DarkSoulsRemastered.exe'
    p.write_bytes(b'unreviewed')
    with pytest.raises(ValueError, match='unreviewed DSR executable'):
        H.native_source(p)


def test_changed_tae_dispatch_refused(game_dir, monkeypatch):
    reader = H.read_supported
    def changed(path):
        data, sections, raw = reader(path)
        def modified(rva, size):
            if rva == 0x33e140 + 229:
                return b'\0'
            return raw(rva, size)
        return data, sections, modified
    monkeypatch.setattr(H, 'read_supported', changed)
    with pytest.raises(ValueError, match='unreviewed hearing TAE229 dispatch'):
        H.native_source(game_dir/'DarkSoulsRemastered.exe')


@pytest.mark.parametrize('payload,start,end', [(b'', 0, 1), (struct.pack('<i', 6), 0, 1),
                                               (struct.pack('<i', 1), float('nan'), 1),
                                               (struct.pack('<i', 1), 1, 1)])
def test_unknown_or_invalid_event_refused(monkeypatch, payload, start, end):
    monkeypatch.setattr(H, 'CLIPS', (200,))
    tae = {200:[SimpleNamespace(type=229, params=payload, start=start, end=end)]}
    with pytest.raises(ValueError, match='hearing'):
        H.events(tae, [{'id':1}])


def test_tables(game_dir):
    from dsconv.gameplay import hearing_tables as T
    data = T.extract(game_dir)
    clips = {c['clip']: c for c in data['clips']}
    assert 0 not in clips and clips[200]['type'] == 1 and clips[500]['type'] == 2 and clips[700]['type'] == 4
    assert clips[700]['start'] == pytest.approx(12/30)
    listeners = {r['think']: r for r in data['listeners']}
    assert listeners[120100] == dict(think=120100, action=1, cut=0, ear=10, forget=300)
    assert all(r['action'] in (1, 2, 3) for r in data['listeners'])
    noses = {r['think']: r['reach'] for r in data['noses']}  # the Titanite Demon of the Parish, a ghost; a hollow has none
    assert noses[230003] == 20 and min(noses.values()) > 0 and 250000 not in noses
    assert data['quiet'] == [dict(ring=123, cut=100)] and data['loud']
    # A skull draws the hollows and the boar's kind, not the silver knights.
    assert 250 * 10 in data['lured'] and 2410 not in data['lured'] and len(data['lured']) == 40
    committed = T.__file__.split('/tools/')[0] + '/src/gameplay/ai/hearing_source_tables.h'
    assert open(committed).read() == T.header(data)
