"""MSB resting clips stay distinct from combat idle and are exported deterministically."""
import json
import os
from pathlib import Path
import pytest
from dsconv.gameplay.melee_equipment import header


def test_reviewed_idle_bindings():
    repo=Path(__file__).resolve().parents[2]
    data=json.loads((repo/'data/gameplay/asylum/melee_equipment.json').read_text())
    expected={1810101:9005,1810102:9000,1810106:9006,1810107:9008,1810108:9010}
    actual={r['entity']:r['idle_clip'] for r in data['npc_variants']}
    for entity,clip in expected.items():
        assert actual[entity]==clip
    assert header(data)==(repo/'src/gameplay/combat/equipment_source_tables.h').read_text()


def test_original_msb_idle_bindings():
    from soulstruct.darksouls1r.maps import MSB
    root=Path(os.environ.get('DSR_GAME_DIR','content/Dark Souls Remastered'))
    if not root.is_dir():pytest.skip('original DSR source not supplied')
    repo=Path(__file__).resolve().parents[2]
    data=json.loads((repo/'data/gameplay/asylum/melee_equipment.json').read_text())
    rows={r['entity']:r for r in data['npc_variants']}
    for part in MSB.from_path(root/'map/MapStudio/m18_01_00_00.msb').characters:
        if part.entity_id in rows:
            assert rows[part.entity_id]['idle_clip']==max(0,int(part.default_animation))
