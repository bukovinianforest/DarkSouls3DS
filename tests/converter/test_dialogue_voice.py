import hashlib
from types import SimpleNamespace

import numpy as np
import pytest

from dsconv import dialogue_voice as V, sound as SD, formats as F
from dsconv.gameplay.oscar_dialogue import HEADER, RECORD, fnv1a
from dsconv.validate import validate_ambience_bytes


def odlg(ids):
    body=b''.join(RECORD.pack(27,i+1,100+i,voice,1)+b'x' for i,voice in enumerate(ids))
    return HEADER.pack(b'ODLG',1,len(ids),len(body),fnv1a(body))+body


def test_odlg_voice_ids():
    assert V.voice_ids(odlg([37000000,0,17000000,37000000]))==[17000000,37000000]
    for blob in (b'',odlg([1])[:-1],odlg([1])+b'x',odlg([1])[:-1]+b'y'):
        with pytest.raises(ValueError):V.voice_ids(blob)


def test_finite_bank_determinism(tmp_path, monkeypatch):
    src=tmp_path/'lines.odlg';src.write_bytes(odlg([37000000,0]))
    s=SD.FsbSample('v037000000.wav',3011,22050,1,0,b'compressed source')
    e=SimpleNamespace(name='v037000000',volume=.582103,min_distance=2.125,max_distance=27.)
    w=SimpleNamespace(bank='frpg_sm10',index=1109)
    monkeypatch.setattr(V,'resolve_voices',lambda *a: ([(37000000,'frpg_sm10',e,w,s)],{}))
    monkeypatch.setattr(SD,'decode_sample',lambda _: (np.sin(np.arange(3011)*.03)*.4)[:,None].astype(np.float32))
    out=tmp_path/'voice.dsb'
    report=V.build_voices(src,tmp_path,[],out,tmp_path/'cache');blob=out.read_bytes()
    assert validate_ambience_bytes(blob)['errors']==[]
    c=F.read_container(blob,F.AMBIENCE_MAGIC,F.AMBIENCE_VERSION)
    assert c.section('ASTR',F.AMBIENT_STREAM)[0][2]==3011
    assert c.section('AEMT',F.AMBIENT_EMITTER)[0][0:2]==(37000000,0)
    assert report['voices'][0]['waveform_sha256']==hashlib.sha256(s.data).hexdigest()
    V.build_voices(src,tmp_path,[],out,None);assert out.read_bytes()==blob
    src.write_bytes(odlg([0]))
    with pytest.raises(ValueError,match='no spoken'):V.build_voices(src,tmp_path,[],out)


def test_original_firelink_voice_bindings(game_dir):
    ids=list(range(37000000,37000010))+list(range(37000100,37000109))+list(range(37000200,37000202))
    ids+=list(range(17000000,17000003))+list(range(17000100,17000103))
    rows,hashes=V.resolve_voices(game_dir/'sound',['frpg_sm10'],ids)
    assert len(rows)==27
    assert set(hashes)=={'frpg_sm10.fev','frpg_sm10.fsb'}
    for voice,project,e,w,s in rows:
        assert e.name==f'v{voice:09d}' and s.name==e.name+'.wav' and s.channels==1
        assert e.volume==pytest.approx(.5821031928062439)
        assert s.length>0 and w.bank==project=='frpg_sm10'
    with pytest.raises(ValueError,match='got 0'):V.resolve_voices(game_dir/'sound',['frpg_sm10'],[999999999])
    # frpg.fev repeats the binding of the bank's own project; it is not a second one.
    rows,_=V.resolve_voices(game_dir/'sound',['frpg_sm10','frpg'],[37000000])
    assert [project for _voice,project,*_rest in rows]==['frpg_sm10']


def test_reject_ambiguous_or_layered_binding(tmp_path, monkeypatch):
    for project in ('a','b'):(tmp_path/f'{project}.fev').write_bytes(b'fixture')
    wave=SD.FevWave('voice.wav','bank',0,100)
    e=SD.FevEvent('v037000000',.5,2.,27.,[0])
    p=SD.FevProject({e.name:e},[(e.name,[wave])])
    monkeypatch.setattr(SD,'read_fev',lambda _:p)
    with pytest.raises(ValueError,match='got 2'):V.resolve_voices(tmp_path,['a','b'],[37000000])
    p.defs[0][1].append(wave)
    with pytest.raises(ValueError,match='layered/variant'):V.resolve_voices(tmp_path,['a'],[37000000])
