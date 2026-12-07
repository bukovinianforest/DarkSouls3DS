"""HKX-only imports retain the requested animation's own TAE events."""
import os
import struct
from pathlib import Path
import pytest
from dsconv.character import TaeError,tae_hkx_imports_ds1,tae_full_imports_ds1,parse_tae_ds1


def fixture():
    d=bytearray(256);d[:4]=b'TAE '
    struct.pack_into('<II',d,8,0x1000b,len(d));struct.pack_into('<II',d,0x54,1,0x60)
    struct.pack_into('<II',d,0x60,7697,0x70);struct.pack_into('<I',d,0x70+24,0x90)
    struct.pack_into('<II',d,0x90,0,0x98);struct.pack_into('<4B',d,0x9c,0,1,0,0)
    struct.pack_into('<i',d,0xa0,7699)
    return d


def test_motion_only_and_full_are_distinct():
    d=fixture();assert tae_hkx_imports_ds1(d)=={7697:7699};assert tae_full_imports_ds1(d)=={}
    struct.pack_into('<I',d,0x90,1);struct.pack_into('<i',d,0x9c,7699)
    assert tae_hkx_imports_ds1(d)=={};assert tae_full_imports_ds1(d)=={7697:7699}


@pytest.mark.parametrize('offset,value',[(0x70+24,400),(0x94,400),(0xa0,0xffffffff),(0x9c,0x200)])
def test_malformed_motion_import(offset,value):
    d=fixture();struct.pack_into('<I',d,offset,value)
    with pytest.raises(TaeError):tae_hkx_imports_ds1(d)


@pytest.mark.parametrize('length',[0,8,70])
def test_short_import(length):
    with pytest.raises(TaeError):tae_hkx_imports_ds1(bytes(length))


def test_original_reverse_hollowing():
    from soulstruct.containers import Binder
    root=Path(os.environ.get('DSR_GAME_DIR','content/Dark Souls Remastered'))
    if not root.is_dir():pytest.skip('original DSR source not supplied')
    b=Binder.from_path(root/'chr/c0000.anibnd.dcx')
    d=bytes(next(e for e in b.entries if e.name.replace('\\','/').endswith('/a00.tae')).data)
    assert tae_hkx_imports_ds1(d)[7697]==7699
    events=parse_tae_ds1(d)
    assert not any(e.type==231 for e in events[7697])
    assert any(e.type==231 and struct.unpack_from('<i',e.params)[0]==10 for e in events[7699])
