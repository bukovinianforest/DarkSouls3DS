import hashlib
import json
import math
import struct
import zlib

import pytest
from dsconv.ai_profiles import build, HEADER, THINK, BINDING, REGION, weapon_category


def test_weapon_categories_keep_upgrade_and_ai_enum_separate():
    rows={100: {'weaponCategory': 1}, 200: {'weaponCategory': 12}, 300: {'weaponCategory': 10},
          400: {'weaponCategory': 11}, 500: {'weaponCategory': 8}}
    assert [weapon_category(rows,i) for i in (108,205,300,400,500,-1,999)]==[0,1,2,3,4,-1,-1]


def test_profiles_preserve_original_bindings_and_regions(game_dir,tmp_path):
    first=build(game_dir,tmp_path/'a');second=build(game_dir,tmp_path/'b')
    a=(tmp_path/'a/original.aip').read_bytes();b=(tmp_path/'b/original.aip').read_bytes()
    assert a==b and first==second
    assert first['sha256']==hashlib.sha256(a).hexdigest()
    h=HEADER.unpack_from(a)
    assert h[:7]==(b'DSAP',1,64,len(a),476,1852,1629)  # three regions of Darkroot only its lent map file has
    assert h[10:13]==(148,192,104) and h[13]==zlib.crc32(a[64:])
    bindings=[BINDING.unpack_from(a,h[8]+i*BINDING.size) for i in range(h[5])]
    binding=next(r for r in bindings if r[0].rstrip(b'\0')==b'm18_01_00_00' and r[3]==1810112)
    assert binding[1].rstrip(b'\0')==b'c2500_0011' and binding[4:8]==(250021,250021,250005,10000)
    oscar=next(r for r in bindings if r[0].rstrip(b'\0')==b'm18_01_00_00' and r[3]==6023)
    assert oscar[-4:]==(209008,1456005,0,1)
    thinks=[THINK.unpack_from(a,h[7]+i*THINK.size) for i in range(h[4])]
    think=next(r for r in thinks if r[0]==250021)
    assert think[1:3]==(10000,250005)
    assert not think[3] & (1<<5) # unknown bMoveOnHearSound is absent, not a verified zero
    regions=[REGION.unpack_from(a,h[9]+i*REGION.size) for i in range(h[6])]
    post=next(r for r in regions if r[0].rstrip(b'\0')==b'm18_01_00_00' and r[1]==1812011)
    assert post[2]==5 and post[3:6]==pytest.approx((-15.45,184.7,46.8),abs=1e-4)
    for r in regions:
        assert all(math.isfinite(v) for v in r[3:])
        rows=[r[6+i*3:9+i*3] for i in range(3)]
        for i in range(3):
            for j in range(3):
                assert sum(x*y for x,y in zip(rows[i],rows[j]))==pytest.approx(float(i==j),abs=1e-5)
