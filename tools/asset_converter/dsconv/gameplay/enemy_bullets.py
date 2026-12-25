"""What the encounter record of an enemy bullet (dsm_format.h EncounterShot) leaves out: volleys and streams, homing,
spheres that grow, bodies and walls a bullet passes, how soon it hits the same target again, and the cloud its child
leaves behind (enemy_bullet_tables.h). Every Bullet row an NpcParam behavior launches.
"""
from __future__ import annotations

import argparse
import math
import re
from pathlib import Path

from ..bomb_fxr import Reader
from ..gameparam import scan_gameparam
from .leveling import f32
from .sources import Sources

ON_EXPIRY = (0,)  # launchConditionType: HitBulletID also starts where the bullet's life ends in the air (native 0x426880)
FRAME = 1 / 60    # the original moves its bullets once a frame


def sphere(b: dict) -> tuple[float, float, float]:
    """hitRadius, hitRadiusMax and the seconds between them (hitRadiusMax -1 or smaller: constant)."""
    small, large = f32(b["hitRadius"]), f32(b["hitRadiusMax"])
    return (small, large, f32(b["spreadTime"])) if large > small else (small, small, 0.0)


def speeds(b: dict) -> tuple[float, float]:
    """minVellocity and maxVellocity; between the two when they are the wrong way round (33800 goes from one to the other
    each frame)."""
    low, high = f32(b["minVellocity"]), f32(b["maxVellocity"])
    return (low, high) if low <= high else ((low + high) / 2,) * 2


def shares(b: dict) -> bool:
    """The bullets of a volley have one hit list (native 0x420400)."""
    return bool(b["isUseSharedHitList"] or b["attachEffectType"])


def fly(b: dict, height: float) -> tuple[float, float, float]:
    """Metres along flat ground and seconds until the bullet lands or its life is over, and its height then (0: landed).
    `height`: of its launch (native 0x425980)."""
    low, high = speeds(b)
    speed, pitch = b["initVellocity"], math.radians(b["shootAngleXZ"])
    vx, vy, x, y, time, flown = speed * math.cos(pitch), speed * math.sin(pitch), 0.0, height, 0.0, 0.0
    while time < b["life"] and y > 0:
        far = flown > b["dist"]
        now = math.hypot(vx, vy) or 1.0
        gain = 0.0 if time < b["accelTime"] else b["accelOutRange" if far else "accelInRange"] / now * FRAME
        vx, vy = vx * (1 + gain), vy * (1 + gain) - b["gravityOutRange" if far else "gravityInRange"] * FRAME
        now = math.hypot(vx, vy) or 1.0
        speed = min(max(now, low), high)
        dx, dy = vx / now * speed * FRAME, vy / now * speed * FRAME
        part = 1.0 if y + dy > 0 else y / -dy
        x, y, time, flown = x + dx * part, max(y + dy * part, 0.0), time + FRAME * part, flown + speed * FRAME * part
        vx, vy = vx / now * speed, vy / now * speed
        if y < 1e-6:
            return x, time, 0.0
    return x, time, y


def ring(bullets: dict, ident: int) -> tuple[float, float]:
    """A fan that goes all round and starts a metre above where it is launched (EmittePosType 2): how far along the ground
    its bullets carry the blow and in how many seconds, those they launch in turn where they land with them. (0, 0) for
    any other bullet."""
    b = bullets[ident]
    if b["numShoot"] < 2 or b["numShoot"] * abs(b["shootAngleInterval"]) < 360 or b["EmittePosType"] != 2:
        return 0.0, 0.0
    reach = time = edge = 0.0
    seen = set()
    while b and ident not in seen:
        seen.add(ident)
        x, seconds, height = fly(b, 1.0 if b["EmittePosType"] == 2 else 0.0)
        reach, time, edge = reach + x, time + seconds, f32(b["hitRadius"])
        if not (b["launchConditionType"] == 0 or b["launchConditionType"] == (255 if height == 0 else 254)):
            break  # 1 and 2: only from water
        ident = int(b["HitBulletID"])
        b = bullets.get(ident)
        if b and b["initVellocity"] == 0:
            break  # it stays: the cloud (extract)
    return reach + edge, time


def harms(attacks: dict, ident: int) -> int:
    """The AtkParam_Npc row of a bullet when it takes HP, stamina or poise; 0 otherwise."""
    a = attacks.get(int(ident))
    return int(ident) if a and any(a[k] > 0 for k in ("atkPhys", "atkMag", "atkFire", "atkThun", "atkStam", "atkSuperArmor")) else 0


def element(attacks: dict, ident: int) -> int:
    """1 magic, 2 fire, 3 lightning: the largest of the attack, 0 without one."""
    a = attacks.get(int(ident)) or {}
    most, kind = max(((a.get(k, 0), i) for i, k in enumerate(("atkMag", "atkFire", "atkThun"), 1)), key=lambda v: (v[0], -v[1]))
    return kind if most > 0 else 0


def effects(src: Sources, wanted: set[int]) -> dict[int, int]:
    """FFX id -> 0xRRGGBB of its first billboard in the middle of its life (Color1 x Color2 of action 71)."""
    from soulstruct.containers import Binder
    colours = {}
    for path in sorted((src.root / "sfx").glob("FRPG_SfxBnd_*.ffxbnd.dcx")):
        missing = wanted - colours.keys()
        if not missing:
            break
        found = {int(m.group(1)): e for e in Binder.from_path(src.path(f"sfx/{path.name}")).entries
                 if (m := re.search(r"f(\d{7})\.ffx$", e.name))}
        for ident in missing & found.keys():
            for action in Reader(bytes(found[ident].data)).actions():
                curves = [[action["fields"].get(f"Color{n}{c}", {}).get("values") for c in "RGB"] for n in (1, 2)]
                if action["kind"] != 71 or not all(v for row in curves for v in row):
                    continue
                rgb = [round(255 * one[len(one) // 2] * two[len(two) // 2]) for one, two in zip(*curves)]
                colours[ident] = rgb[0] << 16 | rgb[1] << 8 | rgb[2]
                break
    return colours


def extract(game_dir: Path) -> dict:
    src = Sources.open(Path(game_dir))
    tables, report = scan_gameparam(src.root)
    bullets, attacks = tables["Bullet"].rows, tables["AtkParam_Npc"].rows
    launched = {int(r["refId"]) for r in tables["BehaviorParam"].rows.values() if r["refType"] == 1}
    rows = []
    for ident in sorted(launched & bullets.keys()):
        b = bullets[ident]
        child = bullets.get(int(b["HitBulletID"]))
        left = bullets.get(int(child["HitBulletID"])) if child else None
        # The third bullet stays as a cloud: still, with an attack of its own.
        if left and not (left["hitRadius"] > 0 and left["life"] > 0 and left["initVellocity"] == 0 and
                         left["atkId_Bullet"] in attacks and child["launchConditionType"] in ON_EXPIRY):
            left = None
        radius, largest, spread = sphere(b)
        reach, reach_time = ring(bullets, int(b["HitBulletID"])) if child else (0.0, 0.0)
        # The child goes on with its parent's hit list when both have one.
        handed = bool(child) and shares(b) and shares(child)
        row = dict(id=ident, radius=radius, radius_max=largest, spread=spread, interval=f32(b["shootInterval"]),
                   record=f32(b["dmgHitRecordLifeTime"]),
                   child_record=f32((b if handed else child)["dmgHitRecordLifeTime"]) if child else 0.0,
                   count=int(b["numShoot"]), yaw=int(b["shootAngle"]), yaw_step=int(b["shootAngleInterval"]),
                   pitch_step=int(b["shootAngleXInterval"]), shared=shares(b), homing_begin=f32(b["homingBeginDist"]),
                   homing_stop=f32(b["hormingStopRange"]), homing_offset=f32(b["hormingOffsetRange"]),
                   accel_delay=f32(b["accelTime"]), min_speed=f32(speeds(b)[0]), aimed=b["lockShootLimitAng"] > 0,
                   reach=f32(reach), reach_time=f32(reach_time), slides=b["FollowType"] == 4,
                   slide_memory=f32(b["prevVelocityDirRate"] / 100), push=f32(b["externalForce"]),
                   linger=int(child["HitBulletID"]) if left else 0, linger_radius=f32(sphere(left)[1] + reach) if left else 0.0,
                   linger_life=f32(left["life"]) if left else 0.0, linger_record=f32(left["dmgHitRecordLifeTime"]) if left else 0.0,
                   penetrate=bool(b["isPenetrate"]), through_map=bool(b["isPenetrateMap"]),
                   attack=harms(attacks, b["atkId_Bullet"]), child_attack=harms(attacks, child["atkId_Bullet"]) if child else 0,
                   linger_attack=harms(attacks, left["atkId_Bullet"]) if left else 0,
                   child_shares=handed,
                   child_on_expiry=bool(child) and b["launchConditionType"] in ON_EXPIRY)
        rows.append(row)
        # What is seen of it: the element of its attack or its child's; a mist or cloud without one has its effect's colour.
        row["element"] = element(attacks, b["atkId_Bullet"]) or (element(attacks, child["atkId_Bullet"]) if child else 0)
        row["effect"] = next((int(x["sfxId_Bullet"]) for x in ((b,) if row["interval"] > 0 else (child, b) if left else ())
                              if x["sfxId_Bullet"] > 0), 0) if not row["element"] else 0
    colours = effects(src, {r["effect"] for r in rows} - {0})
    for r in rows:
        r["colour"] = colours.get(r["effect"], 0)
    return dict(schema=1, bullets=rows, sources=src.manifest(), param_report=report)


def header(d: dict) -> str:
    def f(value) -> str:
        s = format(float(value), ".9g")
        return s + ("" if "." in s or "e" in s else ".0") + "f"
    out = ["// Generated from local DSR by dsconv.gameplay.enemy_bullets.", "#pragma once", "#include <cstdint>",
           "namespace ds::gameplay::enemy_bullet {",
           "// Bullet rows. radius grows to radius_max over spread seconds. interval > 0: a new volley leaves the muzzle that often",
           "// while the TAE event lasts. record (dmgHitRecordLifeTime): a target can be hit again after it; child_record: by the",
           "// child (HitBulletID). linger: the child's own child, a still cloud.",
           "// attack, child_attack, linger_attack: the AtkParam_Npc rows, 0 for one that harms nobody (it may still build a",
           "// status up). shared: the bullets of a volley or a stream have one hit list (isUseSharedHitList), child_shares: their",
           "// children too.",
           "// colour: of a mist or a cloud without a damage element (its FFX), 0 unknown. element: 1 magic, 2 fire, 3 lightning.",
           "// aimed: the muzzle turns to the target (lockShootLimitAng), else it points where its dummy does. From there count",
           "// (numShoot) bullets leave at once, the first turned yaw degrees to the right (shootAngle), each next one by yaw_step",
           "// and up by pitch_step more (shootAngleInterval, shootAngleXInterval); shootAngleXZ is in the encounter record.",
           "// They home (degrees a second there too) after homing_begin metres and until homing_stop from a point up to half of",
           "// homing_offset beside the target. min_speed: also what slows a bullet down leaves it that fast.",
           "// reach > 0: the child is a fan of bullets all round that runs that far along the ground in reach_time seconds.",
           "// slides (FollowType 4): the map does not stop it. It goes on along the surface, keeping slide_memory of its old heading",
           "// (prevVelocityDirRate). push: metres a second it gains towards where it was fired in every frame (externalForce).",
           "struct Row {", "    uint32_t id; float radius,radius_max,spread,interval,record,child_record;",
           "    uint32_t linger; float linger_radius,linger_life,linger_record;",
           "    uint32_t attack,child_attack,linger_attack,colour; uint8_t element; bool penetrate,through_map,child_on_expiry,child_shares,shared,aimed;",
           "    uint8_t count; int16_t yaw,yaw_step,pitch_step; float homing_begin,homing_stop,homing_offset,accel_delay,min_speed,reach,reach_time;",
           "    bool slides; float slide_memory,push;",
           "};", "inline constexpr Row kRows[]={"]
    for r in d["bullets"]:
        out.append("    {" + ",".join([str(r["id"]), *(f(r[k]) for k in ("radius", "radius_max", "spread", "interval", "record", "child_record")),
                                       str(r["linger"]), *(f(r[k]) for k in ("linger_radius", "linger_life", "linger_record")),
                                       *(str(r[k]) for k in ("attack", "child_attack", "linger_attack")),
                                       f"0x{r['colour']:06X}", str(r["element"]),
                                       *(str(r[k]).lower() for k in ("penetrate", "through_map", "child_on_expiry", "child_shares", "shared", "aimed")),
                                       *(str(r[k]) for k in ("count", "yaw", "yaw_step", "pitch_step")),
                                       *(f(r[k]) for k in ("homing_begin", "homing_stop", "homing_offset", "accel_delay", "min_speed",
                                                           "reach", "reach_time")),
                                       str(r["slides"]).lower(), f(r["slide_memory"]), f(r["push"])]) + "},")
    out += ["};", "inline const Row* find(uint32_t id) {", "    unsigned lo=0,hi=sizeof(kRows)/sizeof(kRows[0]);",
            "    while(lo<hi) {const unsigned mid=(lo+hi)/2;if(kRows[mid].id==id)return &kRows[mid];if(kRows[mid].id<id)lo=mid+1;else hi=mid;}",
            "    return nullptr;", "}", "} // namespace ds::gameplay::enemy_bullet", ""]
    return "\n".join(out)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--header", type=Path, required=True)
    a = parser.parse_args()
    data = extract(a.game_dir)
    a.header.write_text(header(data))
    print(len(data["bullets"]), "bullets")
