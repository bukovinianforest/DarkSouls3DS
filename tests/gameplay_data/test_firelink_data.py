"""Firelink dialogue interaction owners must come from the original MSB."""
import pytest
from dsconv.gameplay.firelink import talk_placement


def test_talk_owner_rejects_missing_or_ambiguous():
    with pytest.raises(ValueError, match="got 0"):
        talk_placement([], 102606)
    with pytest.raises(ValueError, match="got 2"):
        talk_placement([{'talk_id': 102606}, {'talk_id': 102606}], 102606)


def test_source_anastacia_talk_proxy(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.gameplay.npc_data import character_placements
    msb = MSB.from_path(game_dir / 'map/MapStudio/m10_02_00_00.msb')
    placements = character_placements(msb)
    body = next(p for p in placements if p['entity'] == 6060)
    owner = talk_placement(placements, 102606)
    assert body['talk_id'] is None
    assert owner['msb_part'] == 'c1000_0001'
    assert owner['position_runtime'] == pytest.approx([-53.17, -64.63, -50.15])
    assert body['position_runtime'] == pytest.approx([-53.07, -64.6, -52])
    for talk, entity in ((102627, 6270), (102607, 6070)):
        assert talk_placement(placements, talk)['entity'] == entity


def test_source_fall_filters(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.gameplay.sources import Sources
    from dsconv.gameplay.event_data import load_script
    msb = MSB.from_path(game_dir / 'map/MapStudio/m10_02_00_00.msb')
    parts = {p.name: p for p in msb.collisions}
    assert parts['h8000B2_0000'].hit_filter_id == 13  # DeathCam, not a floor
    assert parts['h8000B2_0001'].hit_filter_id == 15  # KillPlane, ten metres lower
    assert parts['h8100B2_0001'].hit_filter_id == 14  # LethalFall
    script = load_script(Sources.open(game_dir), 'event/m10_02_00_00.emevd.dcx', 'm10_02_00_00')
    event = script.event(11020352)
    assert [c.args['flag'] for c in event.calls if c.name == 'FlagEnabled'] == [710]
    assert {c.args['collision'] for c in event.calls if c.name == 'DisableMapCollision'} == {1023600, 1023601}
