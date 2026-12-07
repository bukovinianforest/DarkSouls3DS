"""Far LOD must not interpolate across independent source texture charts."""
import numpy as np
import pytest
from dsconv import geometry as G
from dsconv.flver_import import MeshData
from dsconv.materials import classify


def tiled_wall(seam_channel=None):
    positions, triangles, tiled = [], [], []
    for y in range(8):
        for x in range(8):
            n = len(positions)
            positions.extend([(x*.25,y*.25,0),((x+1)*.25,y*.25,0),
                              ((x+1)*.25,(y+1)*.25,0),(x*.25,(y+1)*.25,0)])
            triangles.extend([(n,n+1,n+2),(n,n+2,n+3)])
            tiled.extend([(0,0),(1,0),(1,1),(0,1)])
    pos = np.array(positions, np.float32)
    uv = [pos[:,:2]*4 for _ in range(3)]
    if seam_channel is not None:
        uv[seam_channel] = np.array(tiled, np.float32)
    return MeshData(pos,np.tile([0,0,1],(len(pos),1)).astype(np.float32),
                    np.ones((len(pos),4),np.float32),*uv,np.array(triangles,np.uint32),
                    classify('M[DB][L].mtd',{'g_Diffuse':'wall','g_Lightmap':'light'},True,2),0)


@pytest.mark.parametrize('channel',[0,1])
def test_far_lod_preserves_source_uv_charts(channel):
    mesh = tiled_wall(channel)
    tris = G.simplify_far(mesh,.4)
    assert len(tris) > 0
    geometric_uv = mesh.positions[tris].mean(axis=1)[:,:2]*4
    texture_uv = (mesh.uv0 if channel == 0 else mesh.uv1)[tris].mean(axis=1)
    difference = texture_uv-geometric_uv
    # Whole-tile offsets are equivalent under repeat. Fractional offsets are not.
    assert np.max(np.abs(difference-np.rint(difference))) < 1e-5


def test_seam_free_opaque_wall_still_reduces():
    mesh = tiled_wall()
    tris = G.simplify_far(mesh,.4)
    assert 0 < len(tris) < len(mesh.triangles)
