from dataclasses import replace
import numpy as np
from dsconv import geometry as G,formats as F
from dsconv.flver_import import MeshData
from dsconv.materials import classify


def cards():
    positions=[];triangles=[];uv=[]
    for i in range(20):
        x=i*.1;s=.02 if i else 1.
        n=len(positions)
        positions.extend([(x,0,0),(x+s,0,0),(x+s,s,0),(x,s,0)])
        triangles.extend([(n,n+1,n+2),(n,n+2,n+3)])
        uv.extend([(0,0),(1,0),(1,1),(0,1)])
    pos=np.array(positions,np.float32);uv=np.array(uv,np.float32)
    return MeshData(pos,np.tile([0,0,1],(len(pos),1)).astype(np.float32),
        np.ones((len(pos),4),np.float32),uv,uv.copy(),uv.copy(),
        np.array(triangles,np.uint32),classify('M[D]_Edge.mtd',{'g_Diffuse':'leaves'},False,1),0)


def test_cutout_card_boundaries_survive_both_lods_even_in_low_profile():
    m=cards()
    near,error=G.simplify_mesh(m,.06,.08,lock_border=False)
    far=G.simplify_far(m,.4)
    assert len(near)==len(far)==len(m.triangles)
    assert error==0
    for tris in (near,far):
        assert set(map(tuple,tris))==set(map(tuple,m.triangles))


def test_seam_free_opaque_still_uses_existing_profile_reduction():
    m=cards();m.material.key=replace(m.material.key,blend=F.BLEND_OPAQUE)
    m.uv0=m.uv1=m.uv2=m.positions[:,:2].copy()
    near,_=G.simplify_mesh(m,.06,.08,lock_border=False)
    assert len(near)<len(m.triangles)
    assert len(G.simplify_far(m,.4))<len(m.triangles)


def test_seam_free_opaque_diffuse_in_source_alpha_test_material_keeps_existing_reduction():
    m=cards();m.alpha_cutout=False
    m.uv0=m.uv1=m.uv2=m.positions[:,:2].copy()
    assert len(G.simplify_mesh(m,.06,.08,lock_border=False)[0])<len(m.triangles)
    assert len(G.simplify_far(m,.4))<len(m.triangles)
