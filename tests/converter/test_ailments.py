"""Statuses and the bullets that carry them: the tables are what the generators read from the game."""
from pathlib import Path

from dsconv.gameplay import ailments, enemy_bullets

ROOT = Path(__file__).parents[2]


def test_status_effects_of_the_depths(game_dir):
    data = ailments.extract(game_dir)
    effects = {e["id"]: e for e in data["effects"]}
    # Poison and toxic: the same row builds the status up and runs once it breaks out.
    assert (effects[5251]["kind"], effects[5251]["power"], effects[5251]["hp"], effects[5251]["duration"]) == (0, 45, 9, 180)
    # The mist, the spit and the cloud the spit leaves; the blast between them carries none.
    bullets = {b["id"]: b["effects"][0] for b in data["bullets"]}
    assert (effects[bullets[32700]]["kind"], effects[bullets[32700]]["power"]) == (3, 20)
    assert (effects[bullets[32701]]["kind"], effects[bullets[32701]]["power"]) == (3, 9)
    assert (effects[bullets[32703]]["kind"], effects[bullets[32703]]["power"]) == (3, 10)
    assert 32702 not in bullets
    assert [data["natural"][3][h] for h in (0, 1, 10, 99)] == sorted(data["natural"][3][h] for h in (0, 1, 10, 99))
    assert data["half_life"] == .5
    assert ailments.header(data) == (ROOT / "src/gameplay/progression/ailment_source_tables.h").read_text()


def test_enemy_bullets(game_dir):
    data = enemy_bullets.extract(game_dir)
    rows = {r["id"]: r for r in data["bullets"]}
    mist, spit = rows[32700], rows[32701]
    assert (round(mist["interval"], 3), round(mist["record"], 3), round(mist["radius_max"], 3), mist["penetrate"]) == (.2, .3, .7, True)
    # The spit itself hurts; its blast and the cloud after it only build the curse up.
    assert (spit["attack"], spit["child_attack"], spit["linger_attack"], spit["linger"]) == (32701, 0, 0, 32703)
    assert (round(spit["linger_radius"], 3), spit["linger_life"], spit["linger_record"]) == (2.8, 4, 1)
    # Both are seen in the colour of effects 13270 and 13272; a breath of fire has its element instead.
    assert mist["colour"] == spit["colour"] == 0xBFA577 and mist["element"] == 0
    assert any(r["element"] == 2 and r["interval"] > 0 and not r["colour"] for r in rows.values())
    # Volleys: the butterfly's fan strikes with each of its bullets, that of 30900 once with all three.
    volley = lambda i: tuple(rows[i][k] for k in ("count", "yaw", "yaw_step", "shared"))
    assert [volley(i) for i in (32300, 32200, 30900, 52809)] == [(3, -20, 20, False), (3, -6, 6, False), (3, -6, 6, True), (5, -20, 10, True)]
    assert (rows[35310]["homing_begin"], rows[35310]["homing_stop"], rows[32300]["homing_offset"]) == (5, 25, 2)
    # Quelaag's lava follows her mouth (lockShootLimitAng 0), her other bullets turn to the target.
    assert not rows[52804]["aimed"] and rows[52808]["aimed"] and rows[32300]["aimed"]
    # The golem's slam: a ring of bullets that comes 4 m far; no speed below minVellocity, and between the two when they cross.
    assert round(rows[27100]["reach"], 2) == 4.1 and round(rows[27100]["reach_time"], 2) == .3 and rows[32300]["reach"] == 0
    assert rows[30900]["min_speed"] == 5 and round(rows[33800]["min_speed"], 2) == 4.05
    assert enemy_bullets.header(data) == (ROOT / "src/gameplay/combat/enemy_bullet_tables.h").read_text()


def test_an_attack_that_takes_nothing_is_not_one():
    hurts = dict(atkPhys=0, atkMag=0, atkFire=0, atkThun=0, atkStam=0, atkSuperArmor=0)
    attacks = {1: hurts, 2: dict(hurts, atkFire=10), 3: dict(hurts, atkStam=5)}
    assert [enemy_bullets.harms(attacks, i) for i in (1, 2, 3, 4)] == [0, 2, 3, 0]
    assert [enemy_bullets.element(attacks, i) for i in (1, 2, 3, 4)] == [0, 2, 0, 0]
