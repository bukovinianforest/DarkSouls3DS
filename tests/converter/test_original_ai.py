import hashlib
import struct
import pytest
from dsconv.ai_scripts import HEADER, RECORD, check_chunk, pack, recover


def chunk(extra=b''):
    return bytes.fromhex('1b4c756150010408040608090908') + b'12345678' + extra


def test_pack_deduplicates_and_preserves_binder_order():
    b=chunk();h=hashlib.sha256(b).hexdigest()
    records=[dict(archive='m18_01_00_00',name='250000_battle.lua',entry_id=9,sha256=h),
             dict(archive='m10_00_00_00',name='250000_battle.lua',entry_id=3,sha256=h)]
    out=pack(records,{h:b})
    assert HEADER.unpack_from(out)[:5] == (b'DSAI',1,32,112,2)
    one=RECORD.unpack_from(out,32);two=RECORD.unpack_from(out,144)
    assert one[2]==9 and two[2]==3 and one[3]==two[3]==256
    assert len(out)==256+len(b)
    assert pack(records,{h:b})==out


@pytest.mark.parametrize('offset,value',[(0,0),(4,0x51),(6,8),(7,4),(8,8),(13,4)])
def test_rejects_unknown_bytecode_abi(offset,value):
    b=bytearray(chunk());b[offset]=value
    with pytest.raises(ValueError,match='header'):
        check_chunk(bytes(b))


def test_pack_rejects_bad_identifiers_duplicates_and_identity():
    b=chunk();h=hashlib.sha256(b).hexdigest()
    r=dict(archive='aiCommon',name='goal_list.lua',entry_id=1,sha256=h)
    with pytest.raises(ValueError,match='duplicate'):
        pack([r,r],{h:b})
    for name in ('../evil','x/y','x\\y','x'*64):
        with pytest.raises(ValueError,match='identifier'):
            pack([dict(r,name=name)],{h:b})
    with pytest.raises(ValueError,match='identity'):
        pack([r],{h:chunk(b'changed')})


def test_original_archive_recovery_is_deterministic(game_dir,tmp_path):
    a=recover(game_dir,tmp_path/'one');b=recover(game_dir,tmp_path/'two')
    assert a==b
    assert a['summary']==dict(archives=20,records=619,unique_chunks=310,decompiled=0,failed=0)
    assert (tmp_path/'one/original.dai').read_bytes()==(tmp_path/'two/original.dai').read_bytes()
    assert len({r['sha256'] for r in a['records']})==310
    assert {r['name'] for r in a['records'] if r['archive']=='m18_01_00_00'} >= {
        '223200_battle.lua','250000_battle.lua','250001_battle.lua','250004_battle.lua','250005_battle.lua','255001_battle.lua'}
