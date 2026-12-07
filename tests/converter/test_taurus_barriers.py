"""Original local HKX/MSB witnesses, not VFX-derived geometry or guessed wall dimensions."""
from pathlib import Path
from types import SimpleNamespace
import math
import os
import numpy as np
import pytest
from dsconv import formats as F, object_collision as OC
from dsconv.object_barrier_overlay import append_barriers

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get('DS_SOURCE_ROOT', ROOT/'content/Dark Souls Remastered'))
PARENT = Path(os.environ.get('DS_BARRIER_PARENT', ROOT/'out/reusable-fog-20261203T204650Z/assets/9c0f258451b21244/maps/m10_01_00_00/collision.dsc'))


@pytest.fixture
def original():
    if not (GAME/'obj/o1405.objbnd.dcx').exists() or not PARENT.exists():
        pytest.skip('requires owner local source and frozen fog dataset')
    from soulstruct.darksouls1r.maps import MSB
    msb = MSB.from_path(GAME/'map/MapStudio/m10_01_00_00.msb')
    wanted = frozenset(('o1405_0000', 'o1406_0000'))
    objects, decisions = OC.load_object_collision(msb, GAME/'obj', print, part_names=wanted)
    assert {o.name for o in objects} == wanted
    return msb, objects, decisions


def test_actual_havok_box_transform(original):
    from soulstruct.containers import Binder
    from soulstruct.havok.core import HKX
    msb, objects, decisions = original
    for obj, entity, yaw in zip(objects, (1011890, 1011892), (-100, -60)):
        part = next(p for p in msb.objects if p.entity_id == entity)
        assert part.rotate.y == yaw and obj.name == part.name
        assert decisions[obj.model] == 'event barrier (EMEVD 11010901)'
        binder = Binder.from_path(GAME/f'obj/{obj.model}.objbnd.dcx')
        body = HKX.from_bytes(next(e for e in binder.entries if e.name.endswith(obj.model+'.hkx')).data).root.namedVariants[0].variant.systems[0].rigidBodies[0]
        shape = body.collidable.shape
        box = shape.childShape.childShape
        assert body.collidable.broadPhaseHandle.collisionFilterInfo == 0
        assert len(obj.vertices) == 8 and len(obj.faces) == 12
        # Independent analytic transform of the original box corners: body translation,
        # MSB yaw, then Z mirror. No call to coords or the production shape converter.
        half = np.array(list(box.halfExtents)[:3])+box.radius
        shift = np.array(list(shape.translation)[:3])+np.array(body.motion.motionState.transform[12:15])
        expected = []
        a = math.radians(yaw)
        for x in (-half[0], half[0]):
            for y in (-half[1], half[1]):
                for z in (-half[2], half[2]):
                    xx, yy, zz = np.array((x, y, z))+shift
                    expected.append((math.cos(a)*xx+math.sin(a)*zz+part.translate.x,
                                     yy+part.translate.y,
                                     -(-math.sin(a)*xx+math.cos(a)*zz+part.translate.z)))
        np.testing.assert_allclose(obj.vertices, np.array(expected), atol=1e-5, rtol=0)


def test_overlay_preserves_every_existing_record(original):
    _, objects, _ = original
    before = F.read_collision(PARENT.read_bytes())
    after = F.read_collision(append_barriers(before.data, objects))
    for tag in before.sections:
        old, count = before.section(tag)
        new, new_count = after.section(tag)
        if tag in ('CVTX', 'CTRI', 'CPRT'):
            assert new[:len(old)] == old
        elif tag not in ('GRDO', 'GRDI'):
            assert (new, new_count) == (old, count)
    old_offsets = np.frombuffer(before.section('GRDO')[0], '<u4')
    old_indices = np.frombuffer(before.section('GRDI')[0], '<u4')
    new_offsets = np.frombuffer(after.section('GRDO')[0], '<u4')
    new_indices = np.frombuffer(after.section('GRDI')[0], '<u4')
    old_triangles = before.section('CTRI')[1]
    for i in range(len(old_offsets)-1):
        existing = new_indices[new_offsets[i]:new_offsets[i+1]]
        np.testing.assert_array_equal(existing[existing < old_triangles], old_indices[old_offsets[i]:old_offsets[i+1]])
    with pytest.raises(ValueError, match='already present'):
        append_barriers(after.data, objects)


def test_unknown_instance_does_not_inherit_cached_model(original):
    msb, objects, _ = original
    part = next(p for p in msb.objects if p.entity_id == 1011890)
    impostor = SimpleNamespace(model=part.model, name='o1405_0001', entity_id=999999)
    items, _ = OC.load_object_collision(SimpleNamespace(objects=[part, impostor]), GAME/'obj', print)
    assert [o.name for o in items] == ['o1405_0000']
