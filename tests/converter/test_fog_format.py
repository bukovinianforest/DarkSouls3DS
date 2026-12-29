import struct,zlib
import pytest
from dsconv.fog_gates import HEADER,PROFILE,GATE,MAX_GATES,BINDINGS,write_container

def profile():return PROFILE.pack(1,1,6,1.2,200/255,-.04,-.06)
def gate(key):return GATE.pack(key,123,*([0.]*38),1)
@pytest.mark.parametrize('count',[0,1,3,MAX_GATES])
def test_container_count_length_crc(tmp_path,count):
    path=tmp_path/'fog.fgx';p=[profile()] if count else [];g=[gate(i+1) for i in range(count)]
    write_container(path,p,g);b=path.read_bytes();assert HEADER.unpack_from(b)==(b'FGX2',2,count,len(p),len(b)-HEADER.size,zlib.crc32(b[HEADER.size:]))
    assert b[HEADER.size:]==b''.join(p+g)
@pytest.mark.parametrize('p,g',[
    ([profile()],[gate(1)]*(MAX_GATES+1)),
    ([profile()],[]),([], [gate(1)]),
    ([profile(),profile()],[gate(1)]),([profile()],[gate(1),gate(1)]),
    ([profile()],[gate(0)]),([profile()], [gate(1)[:-1]]),
    ([PROFILE.pack(2,1,6,1.2,1,0,0)],[gate(1)]),
])
def test_container_rejects_invalid(tmp_path,p,g):
    with pytest.raises(ValueError):write_container(tmp_path/'bad.fgx',p,g)
def test_confirmed_bindings_only():
    assert BINDINGS['m18_01_00_00']==((1811991,81802),(1811701,81805))
    # Taurus entry/exit, the Bell Gargoyle entry and tower-door walls (EMEVD 11010001), the walls of light (11010090).
    assert BINDINGS['m10_01_00_00']==((1011891,81005),(1011893,81006),(1011991,81003),(1011993,81004),(1011701,81019),(1011703,81016))
    assert BINDINGS['m10_02_00_00']==()
