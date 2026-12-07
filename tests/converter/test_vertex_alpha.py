"""Actual Firelink source-material repair, with byte-identical nonmaterial data."""
import os
from pathlib import Path
import pytest
from dsconv import formats as F
from dsconv.vertex_alpha import restore_source_alpha
from dsconv.material_source import load_material_params


def test_source_material_repair_preserves_world():
    root, game = os.environ.get('DS_REVIEW_BUNDLE'), os.environ.get('DS_GAME_ROOT')
    if not root or not game:
        pytest.skip('requires private review bundle and owner MTD source')
    data = (Path(root) / 'maps/m10_02_00_00/scene.dsm').read_bytes()
    old = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    mats = old.section('MATL', F.MATERIAL)
    names = [m[-1].split(b'\0', 1)[0].decode() for m in mats]
    definitions = load_material_params(Path(game), names)
    fixed, changes = restore_source_alpha(data, definitions)
    new = F.read_container(fixed, F.SCENE_MAGIC, F.SCENE_VERSION)
    assert {33, 48} <= {c['material'] for c in changes}
    assert mats[33][4] == mats[48][4] == F.BLEND_OPAQUE
    for i in (33, 48):
        assert definitions[names[i].lower()]['g_BlendMode'] == 2
        assert new.section('MATL', F.MATERIAL)[i][4] == F.BLEND_ALPHA
        assert new.section('MATL', F.MATERIAL)[i][6] == F.PASS_TRANSPARENT
    assert len(data) == len(fixed)
    assert data[old.meta_end:] == fixed[new.meta_end:]
    for tag in old.sections:
        if tag != 'MATL':
            assert old.section(tag) == new.section(tag)
    affected = {c['material'] for c in changes}
    for i, (a, b) in enumerate(zip(mats, new.section('MATL', F.MATERIAL))):
        if i not in affected:
            assert a == b
        else:
            assert a[:4] == b[:4] and a[5] == b[5] and a[7:] == b[7:]
    assert restore_source_alpha(fixed, definitions) == (fixed, [])
    assert restore_source_alpha(data, {}) == (data, [])
    broken = bytearray(data);broken[old.meta_end-1] ^= 1
    with pytest.raises(ValueError):
        restore_source_alpha(broken, definitions)


def test_alpha_test_opacity_sources():
    """Synthetic: shared material keys, both LODs and the writer's alpha rounding."""
    from types import SimpleNamespace as Mesh
    import numpy as np
    from dsconv.vertex_alpha import alpha_test_drawn_opaque, mesh_vertex_opacity

    def mesh(material, alpha, tris, lod1=None):
        colors = np.ones((len(alpha), 4), np.float32)
        colors[:, 3] = alpha
        return Mesh(material=material, colors=colors, triangles=np.array(tris),
                    triangles_lod1=None if lod1 is None else np.array(lod1))
    meshes = [
        mesh(0, [1, 1, 1, 0], [[0, 1, 2]]),                   # alpha 0 only on an unreferenced vertex
        mesh(1, [1, 254.4 / 255, 1], [[0, 1, 2]]),            # rounds to 254: opacity source
        mesh(2, [1, 254.6 / 255, 1], [[0, 1, 2]]),            # rounds to 255: none
        mesh(3, [1, 1, 1, 0], [[0, 1, 2]], [[0, 2, 3]]),      # only the far LOD references alpha 0
        mesh(4, [1, 1, 1], [[0, 1, 2]]), mesh(4, [0, 1, 1], [[0, 1, 2]]),  # key shared by two meshes
    ]
    assert mesh_vertex_opacity(meshes) == {1, 3, 4}
    lm, lit, blend2 = F.MAT_LIGHTMAP, F.MAT_LIT, F.MAT_LIGHTMAP_BLEND2
    assert alpha_test_drawn_opaque(F.BLEND_ALPHATEST, lm, False, False)
    assert not alpha_test_drawn_opaque(F.BLEND_ALPHATEST, lm, False, True)
    assert not alpha_test_drawn_opaque(F.BLEND_ALPHATEST, lit, False, True)
    assert not alpha_test_drawn_opaque(F.BLEND_ALPHATEST, lm, True, False)
    assert alpha_test_drawn_opaque(F.BLEND_ALPHATEST, blend2, False, True)   # layer weight, not opacity
    for blend in (F.BLEND_OPAQUE, F.BLEND_ALPHA, F.BLEND_ADD):
        assert not alpha_test_drawn_opaque(blend, lm, False, False)


def _bundle_scenes():
    root, game = os.environ.get('DS_REVIEW_BUNDLE'), os.environ.get('DS_GAME_ROOT')
    if not root or not game:
        pytest.skip('requires private review bundle and owner MTD source')
    for mid in ('m18_01_00_00', 'm10_01_00_00', 'm10_02_00_00'):
        data = (Path(root) / 'maps' / mid / 'scene.dsm').read_bytes()
        mats = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION).section('MATL', F.MATERIAL)
        names = [m[-1].split(b'\0', 1)[0].decode() for m in mats]
        yield mid, data, load_material_params(Path(game), names)


def test_bundle_alpha_tests_keep_vertex_opacity():
    """Contract on a whole bundle: no source alpha test is drawn opaque while vertex alpha < 255."""
    from dsconv.vertex_alpha import restore_vertex_opacity_alpha_test
    pending = {mid: [c['material'] for c in restore_vertex_opacity_alpha_test(data, defs)[1]]
               for mid, data, defs in _bundle_scenes()}
    assert pending == {mid: [] for mid in pending}


def test_vertex_opacity_repair_is_metadata_only():
    from dsconv.vertex_alpha import restore_vertex_opacity_alpha_test, scene_vertex_opacity
    for _mid, data, defs in _bundle_scenes():
        old = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
        fixed, changes = restore_vertex_opacity_alpha_test(data, defs)
        new = F.read_container(fixed, F.SCENE_MAGIC, F.SCENE_VERSION)
        assert len(fixed) == len(data) and data[old.meta_end:] == fixed[new.meta_end:]
        for tag in old.sections:
            if tag != 'MATL':
                assert old.section(tag) == new.section(tag)
        changed = {c['material'] for c in changes}
        before, after = old.section('MATL', F.MATERIAL), new.section('MATL', F.MATERIAL)
        textures = old.section('TEXT', F.TEXTURE_ENTRY)
        for i, (a, b) in enumerate(zip(before, after)):
            if i not in changed:
                assert a == b
                continue
            assert a[:4] == b[:4] and a[5:] == b[5:]
            assert (a[4], b[4]) == (F.BLEND_OPAQUE, F.BLEND_ALPHATEST)
            assert defs[a[-1].split(b'\0', 1)[0].decode().lower()]['g_BlendMode'] == 1
            assert a[3] != F.MAT_LIGHTMAP_BLEND2 and not textures[a[0]][5] & F.TEX_HAS_ALPHA
        assert scene_vertex_opacity(data, changed) == changed
        assert restore_vertex_opacity_alpha_test(fixed, defs) == (fixed, [])
        assert restore_vertex_opacity_alpha_test(data, {}) == (data, [])
