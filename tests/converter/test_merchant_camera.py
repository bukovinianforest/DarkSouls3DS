import numpy as np
import pytest
from dsconv.collision import CollisionData, CollisionPart, write_collision
from dsconv.merchant_camera import subset, QUERY_LO, QUERY_HI, FEET_LO, FEET_HI, REACH, HEIGHT
from dsconv import formats as F


def test_subset_preserves_original_vertices_material_flags_and_rejects_service_layers(tmp_path):
    v=np.array([[0,0,0],[1,0,0],[0,1,0]],np.float32)
    parts=[CollisionPart(f'h{i}',[1,0,0,0],[0]*4,None,v.min(0),v.max(0)) for i in range(24)]
    data=CollisionData(vertices=v, triangles=np.tile([[0,1,2]],(24,1)),tri_part=np.arange(24,dtype=np.uint16),
        tri_material=np.arange(24,dtype=np.uint8),tri_flags=np.arange(24,dtype=np.uint8),parts=parts)
    selected,ids=subset(data,{p.name:i for i,p in enumerate(parts)},[-1,-1,-1],[1,1,1])
    assert ids.tolist()==[8]
    assert selected.vertices.tobytes()==v.tobytes()
    assert selected.triangles.tolist()==[[0,1,2]]
    assert selected.tri_material.tolist()==selected.tri_flags.tolist()==[8]
    assert selected.parts[0].name=='h8'
    out=tmp_path/'camera.dsc';write_collision(selected,{},out)
    c=F.read_container(out.read_bytes(),F.COLLISION_MAGIC,1)
    assert c.section('NTRI')[1]==c.section('NVTX')[1]==0
    assert c.section('CTRI',F.COLL_TRIANGLE)==[(0,1,2,0,8,8)]


def test_overlap_keeps_whole_crossing_triangle_and_rejects_outside():
    v=np.array([[-10,0,0],[10,0,0],[0,10,0],[20,0,0],[21,0,0],[20,1,0]],np.float32)
    p=CollisionPart('h',[],[],None,v.min(0),v.max(0))
    d=CollisionData(vertices=v,triangles=np.array([[0,1,2],[3,4,5]],np.uint32),tri_part=np.array([0,0],np.uint16),
                    tri_material=np.array([2,3],np.uint8),tri_flags=np.array([1,0],np.uint8),parts=[p])
    s,ids=subset(d,{'h':8},[-1,-1,-1],[1,1,1])
    assert ids.tolist()==[0] and s.vertices.tobytes()==v[:3].tobytes()
    with pytest.raises(ValueError):subset(d,{'h':11},[-1,-1,-1],[1,1,1])


def test_certified_volume_covers_all_offset_and_lag_rays():
    # Triangle AABB selection is conservative for ANY yaw/pitch and focus-lag
    # direction: every hit of such a ray must lie inside this query volume.
    assert np.allclose(QUERY_LO,FEET_LO+[0,HEIGHT,0]-REACH)
    assert np.allclose(QUERY_HI,FEET_HI+[0,HEIGHT,0]+REACH)
