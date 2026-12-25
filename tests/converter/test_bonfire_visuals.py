"""Limited FXR1 reader: independent synthetic bounds cases and original source evidence."""
import math
import struct
import pytest
from conftest import ROOT
from dsconv.bonfire_visuals import flame_source, FLAME_RECORD


def synthetic():
    b=bytearray(1024)
    b[:4]=b'FXR\0'
    struct.pack_into('<IQII',b,4,0x10000,48,960,3)
    struct.pack_into('<3Q',b,960,80,64,72)
    struct.pack_into('<IIQ',b,48,71,500,0)
    struct.pack_into('<i',b,112,61617)
    for i in range(4):
        struct.pack_into('<QQ',b,48+352+i*16,4,600+i*24)
        struct.pack_into('<I4f',b,600+i*24,2,0,2,.5,.5)
    return b


def test_bounded_reader():
    result=flame_source(synthetic())
    assert result['texture']==61617 and result['color']==[.5]*4 and result['lifetime']==2
    assert FLAME_RECORD.size==48


@pytest.mark.parametrize('failure',['header','table','color-ref','curve-size','nan','animated-rgb','lifetime','missing-pointer'])
def test_reject_corrupt_references(failure):
    b=synthetic()
    if failure=='header': b[0]=0
    elif failure=='table': struct.pack_into('<I',b,16,1024)
    elif failure=='color-ref': struct.pack_into('<Q',b,48+360,10000)
    elif failure=='curve-size': struct.pack_into('<I',b,600,65)
    elif failure=='nan': struct.pack_into('<f',b,612,math.nan)
    elif failure=='animated-rgb': struct.pack_into('<f',b,616,.75)
    elif failure=='lifetime':
        for i in range(4): struct.pack_into('<f',b,608+i*24,0)
    elif failure=='missing-pointer': struct.pack_into('<Q',b,960,0)
    with pytest.raises(ValueError):flame_source(bytes(b))


def test_original_flame_colour():
    from soulstruct.containers import Binder
    path=ROOT/'content/Dark Souls Remastered/sfx/FRPG_SfxBnd_CommonEffects.ffxbnd.dcx'
    if not path.exists(): pytest.skip('local original DSR source unavailable')
    binder=Binder.from_path(path)
    data=next(e.data for e in binder.entries if e.name.endswith('f0090000.ffx'))
    source=flame_source(data)
    assert source['color']==pytest.approx([1,143/255,64/255,1])
    assert source['lifetime']==2


@pytest.mark.parametrize('map_id,entity,placed',[('m12_00_00_01',1201961,True),('m18_00_00_00',1801960,False)])
def test_maps_without_own_script_or_known_bonfire(game_dir,tmp_path,monkeypatch,map_id,entity,placed):
    """m12_00_00_01 uses the script of its block; the Kiln's bonfire is another model and gets no flame."""
    from types import SimpleNamespace
    from dsconv import bonfire_visuals as BV, textures as T
    monkeypatch.setattr(T,'Tex3dsConverter',lambda *a: SimpleNamespace(convert_all=lambda *b: [SimpleNamespace(gpu_bytes=65536)]))
    records,report=BV.convert(game_dir,map_id,tmp_path,tmp_path,tmp_path)
    assert [r[3] for r in records]==([entity] if placed else [])
    assert [o['entity'] for o in report.get('unsupported_objects',[])]==([] if placed else [entity])
