"""Verify the installed Parish delta, including preservation of the original Burg instances."""
import os
from pathlib import Path

import pytest
from dsconv import coords, formats as F
from dsconv.gameparam import npc_display_mask, scan_gameparam
from dsconv.gameplay import burg_encounters as B


def test_real_garrison_delta(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    if not all(os.environ.get(k) for k in ('DS_PARISH_BASE', 'DS_PARISH_BUNDLE')):
        pytest.skip('set DS_PARISH_BASE and DS_PARISH_BUNDLE to compare the private payloads')
    base, final = (Path(os.environ[k]) for k in ('DS_PARISH_BASE', 'DS_PARISH_BUNDLE'))
    source = MSB.from_path(game_dir / 'map/MapStudio' / (B.MAP + '.msb'))
    parts = {p.name: p for p in source.characters}
    params = scan_gameparam(game_dir)[0]['NpcParam'].rows
    assert len(set(B.PARISH_GARRISON)) == 11
    for model, poses in (('c2500', {9005,9006,9008}), ('c2550', {7100})):
        rel = Path('maps') / B.MAP / 'chars' / model / (model + '.dsa')
        old, new = (F.read_character((folder / rel).read_bytes()) for folder in (base, final))
        assert list(old.sections) == list(new.sections)
        for tag in old.sections:
            before, after = old.section(tag)[0], new.section(tag)[0]
            if tag in ('INST','ANIM','KEYS','EVNT','RMIX','RMOT'):
                assert after.startswith(before), (model, tag)
            else:
                assert after == before, (model, tag)
        old_clips = {r[0] for r in old.section('ANIM',F.CHAR_ANIM)}
        new_clips = {r[0] for r in new.section('ANIM',F.CHAR_ANIM)}
        assert new_clips-old_clips == poses
        rows = new.section('INST', F.CHAR_INSTANCE)[len(old.section('INST',F.CHAR_INSTANCE)):]
        local = [parts[n] for n in B.PARISH_GARRISON if parts[n].model.name == model]
        assert len(rows) == len(local)
        for row, p in zip(rows, local, strict=True):
            groups = [sum(1<<(b%32) for b in p.draw_groups.enabled_bits if b//32==i) for i in range(4)]
            expected = F.CHAR_INSTANCE.pack(F.fixed_str(p.name,32), *coords.game_point_to_runtime(p.translate),
                        coords.game_yaw_to_runtime(p.rotate.y), *groups, p.entity_id,
                        npc_display_mask(params[p.character_id]) | 0x80000000)
            assert F.CHAR_INSTANCE.pack(*row) == expected
