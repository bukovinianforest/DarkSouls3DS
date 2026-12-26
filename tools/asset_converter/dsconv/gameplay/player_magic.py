"""Player spells: original Magic/Bullet/AtkParam_Pc/SpEffectParam/EquipParamWeapon/CalcCorrectGraph and
c0000 TAE cast cues.

Seven kinds (KINDS): a shot (one flying bullet, optionally with a blast child), a burst (a static bullet at
the caster), an effect on the caster (self_effects), a buff of the right-hand weapon (weapon_coating), soul
masses (_orbs: bullets that wait around the caster until they see somebody), a flow (_flow: streams, pillars,
mists and whatever else needs more than one bullet or attack) and the way home (Homeward).
c0000 ESD machine 1 plays a wind-up (62xx left hand, 63xx right) and then 64xx (catalyst in the left hand) or
65xx (right hand) by Magic.refType (GetMagicAnimType); TAE event 64 (CastHighlightedMagic) is the cast at its
dummy: an instant one, or one that goes on until the event ends. The wind-up ends with its clip, or earlier:
TAE event 300 with flag 93 and stat 5 opens it for the caster's cast skill (native 0x33EF00, 0x3660A0: where
dexterity lies between Magic.analogDexiterityMin and Max) from 1 at the start of the event to 0 at its end. A clip
that fully imports another one in a00.tae is named by its source. 6299/6399: failed cast.
Not settled by data (native code): the attunement slot table, the catalyst magic-adjust formula, the
radius other players get of an area heal. The runtime documents its choices for those.
Dark Bead (3720) fires numShoot pellets in a fan (Bullet.shootAngle .. step shootAngleInterval, horizontal: the axis is not confirmed
in native code) and changes gravity at Bullet.dist (gravityInRange before it, gravityOutRange after). Spells left out: the dark ones of the Great Hollow, Tranquil Walk of Peace, Escape Death. What a miracle does to allies is not carried over.
"""
import math
import struct
from pathlib import Path
from ..gameparam import scan_gameparam
from ..character import parse_tae_ds1, tae_full_imports_ds1
from .enemy_bullets import ON_EXPIRY, effects, shares, sphere
from .sources import Sources

SHOTS = (3000, 3010, 3020, 3030, 3060, 3070, 3710, 3720, 4000, 4010, 4020, 4100, 4110, 4530, 5320, 5500, 5510, 5520)
BURSTS = (5300, 5310)
SELF_SPELLS = (3300, 3310, 3410, 3500, 3510, 3530, 3540, 3550, 3600, 3610, 4300, 4310, 4400, 5000, 5010, 5020, 5030, 5040, 5050, 5400, 5600,
               5610, 5700, 5810)
WEAPON_BUFFS = (3100, 3110, 3120, 3400, 5900, 5910)
ORBS = (3040, 3050, 3740)
FANS = (3720,)       # shots of numShoot pellets: Spell.pellets, fan (degrees between two), far_gravity
FLOWS = (3520, 3730, 4030, 4040, 4050, 4060, 4200, 4210, 4220, 4360, 4500, 4510, 4520, 5100, 5110)
RETURNS = (5210,)
SPELLS = tuple(sorted(SHOTS + BURSTS + SELF_SPELLS + WEAPON_BUFFS + ORBS + FLOWS + RETURNS))
KINDS = {**dict.fromkeys(SHOTS, 0), **dict.fromkeys(BURSTS, 1), **dict.fromkeys(SELF_SPELLS, 2),
         **dict.fromkeys(WEAPON_BUFFS, 3), **dict.fromkeys(ORBS, 4), **dict.fromkeys(FLOWS, 5), **dict.fromkeys(RETURNS, 6)}
DECOY = 520         # SpEffect 520: whoever hears its bullet goes there (native 0x626520)
RETORT = 5710       # the Magic row Karmic Justice casts by itself (native 0x3BEBB0)
TOUCHES = (1200, 1210, 1220, 1230, 630)   # SpEffects of a mist or a touch: poison, toxin, corrosion, Dark Fog's poison, Undead Rapport
# The base ids of every obtainable catalyst, the Pyromancy Flame's 15 + 5 levels (each its own row with a higher
# correctMagic) and the talismans. The Skull Lantern 1396000 casts nothing.
CATALYSTS = (*range(1300000, 1309000, 1000), *range(1330000, 1331501, 100), *range(1332000, 1332501, 100),
             1360000, 1361000, 1362000, 1363000, 1365000, 1366000, 1367000)
GRAPHS = (11, 12, 13, 14, 15, 16)
# Magic.refType -> c0000 cast clip of the left hand; the right hand plays it + 100 unless the ESD state names
# one clip for both (ONE_CLIP).
CAST_CLIPS = {0: 6400, 1: 6401, 2: 6402, 3: 6403, 4: 6420, 5: 6404, 6: 6405, 8: 6407, 9: 6408, 10: 6409, 11: 6410, 12: 6422, 13: 6411,
              15: 6414, 16: 6415, 17: 6516, 18: 6417, 19: 6418, 20: 6419, 22: 6424, 23: 6425, 24: 6426}
ONE_CLIP = (1, 15, 17)
# The wind-up of a cast clip is the clip 200 before it (ESD states 133 to 181).
WIND = 200
# Goes round while the button is held and a use is left, then lets go with the clip 200 after it.
HELD, RELEASE = 23, 200
# Full TAE imports of a00.tae among those clips (extract() checks them): the pack stores the source clip.
CAST_IMPORTS = {6420: 6403, 6520: 6503, 6522: 6422, 6517: 6417,
                6220: 6203, 6320: 6303, 6322: 6222, 6317: 6217}
FAILED_CLIPS = (6299, 6399)
SKILL_CANCEL, SKILL_STAT = 93, 5      # TAE 300: IsAnimEndBySkillCancel (ESD test 313) by the character's cast skill (+0x198)
# Native code of the soul masses (0x4205C0, 0x420B30, 0x428220 of the reviewed executable): they stand on an arc of 160
# degrees above the caster, look around after 2 s, and a player with less intelligence gets fewer.
ORB_LIMIT = 5
ORB_ARC, ORB_RADIUS, ORB_HEIGHT, ORB_DELAY = 2.79252672, 0.5, 0.75, 2.0      # radius and height: of the caster's height
ORB_CASTER = 1.5                # NpcParam 0 hitHeight, the player's; a person's own row has 0
ORB_MINDS = (15, 19, 25, 31)    # intelligence of the second, third, fourth and fifth
# The cast clips of one motion are one clip pack, wp_a<CAST_PACK_BASE + clip - 6400>; the failed casts stay with the
# catalyst meshes in wp_a41. The runtime keeps the selected spell's pack.
CAST_PACK_BASE = 200


def cast_clip(motion: int, hand: int, stage: int = 0) -> int:
    """stage: 0 the cast, -WIND its wind-up, RELEASE the end of the held one."""
    clip = CAST_CLIPS[motion] + (100 if hand and motion not in ONE_CLIP else 0) + stage
    return CAST_IMPORTS.get(clip, clip)


def cast_pack(motion: int) -> int:
    return CAST_PACK_BASE + min(cast_clip(motion, 0), cast_clip(motion, 1)) % 100


def cast_packs() -> dict[int, list[int]]:
    """Pack id -> its clip ids; motions that resolve to the same clips share a pack."""
    out = {}
    for motion in CAST_CLIPS:
        stages = (0, -WIND, RELEASE) if motion == HELD else (0, -WIND)
        out.setdefault(cast_pack(motion), set()).update(cast_clip(motion, h, stage) for h in (0, 1) for stage in stages)
    return {k: sorted(v) for k, v in sorted(out.items())}


REQUIRED_CLIPS = tuple(sorted({c for clips in cast_packs().values() for c in clips} | set(FAILED_CLIPS)))
SCHOOLS = {0: "sorcery", 1: "miracle", 2: "pyromancy"}


def _cue(events, clip):
    cues = [e for e in events if e.type == 64]
    if len(cues) != 1:
        raise ValueError(f"cast clip {clip} no longer has one TAE64 cast cue")
    dummy, goes_on = struct.unpack_from("<ii", cues[0].params)
    return cues[0].start, dummy, cues[0].end if goes_on else 0.0


def _wind(events, clip):
    """When the wind-up may end early: for a cast skill of 1 and of 0; (0, 0) when nothing shortens it."""
    found = []
    for e in events:
        if e.type == 300:
            flag, stat, first, last = struct.unpack_from("<hhff", e.params)
            if flag != SKILL_CANCEL:
                continue
            if (stat, first, last) != (SKILL_STAT, 1.0, 0.0):
                raise ValueError(f"wind-up {clip}: unreviewed cancel window")
            found.append((e.start, e.end))
    if len(found) > 1:
        raise ValueError(f"wind-up {clip}: {len(found)} cancel windows")
    return found[0] if found else (0.0, 0.0)


def _shot(tables, sid, magic, row):
    """Fill `row` with the bullet of a shot or a burst and its attack."""
    if magic["refCategory"] != 1:
        raise ValueError(f"Unreviewed spell reference {sid}")
    b = tables["Bullet"].rows[magic["refId"]]
    # A child of launchConditionType 1 or 2 starts on water only (KB bullet.child_launch): no water surface in the
    # collision data, so a lightning spear keeps its own hit and drops the child. Type 0: on landing and at the end of life.
    child = b["HitBulletID"] if b["launchConditionType"] not in (1, 2) else -1
    c = tables["Bullet"].rows[child] if child >= 0 else None
    attack = (c or b)["atkId_Bullet"]
    burst = KINDS[sid] == 1
    fan = sid in FANS
    if (b["numShoot"] != 1 and not fan) or not attack or (c is not None and (b["atkId_Bullet"] or b["launchConditionType"])) or \
            burst != (b["initVellocity"] == 0) or (burst and c is not None) or b["accelInRange"] != b["accelOutRange"] or \
            (b["gravityInRange"] != b["gravityOutRange"] and not fan):
        raise ValueError(f"Unreviewed spell bullet {sid}")
    if fan:
        n, step = b["numShoot"], b["shootAngleInterval"]
        if not 1 < n <= 9 or step <= 0 or b["shootAngle"] != -(n - 1) * step / 2 or child >= 0 or b["accelInRange"] != b["accelOutRange"]:
            raise ValueError(f"Unreviewed fan {sid}")
        row.update(pellets=n, fan=float(step), far_gravity=float(b["gravityOutRange"]))
    a = tables["AtkParam_Pc"].rows[attack]
    if a["atkAttribute"] != 4:
        raise ValueError(f"Unreviewed spell attack {sid}")
    row.update(bullet=magic["refId"], child=max(child, 0), attack=attack, physical=float(a["atkPhys"]),
               magic=float(a["atkMag"]), fire=float(a["atkFire"]), lightning=float(a["atkThun"]),
               stamina=float(a["atkStam"]), poise=float(a["atkSuperArmor"]), level=a["dmgLevel"], lifetime=b["life"])
    if burst:
        row.update(blast=b["hitRadius"], blast_max=max(b["hitRadiusMax"], b["hitRadius"]), spread=b["spreadTime"],
                   life=b["life"], radius=min(b["hitRadius"], 0.1))
        return
    row.update(initial=b["initVellocity"], maximum=b["maxVellocity"], minimum=b["minVellocity"], accel_time=b["accelTime"],
               acceleration=b["accelInRange"], range=b["dist"], radius=b["hitRadius"], homing=float(b["homingAngle"]),
               homing_begin=b["homingBeginDist"], homing_stop=b["hormingStopRange"], gravity=b["gravityInRange"], pierce=bool(b["isPenetrate"]))
    if c is not None:
        row.update(blast=c["hitRadius"], blast_max=max(c["hitRadiusMax"], c["hitRadius"]), spread=c["spreadTime"],
                   life=c["life"], expiry=True)


def _orbs(tables, sid, magic, row):
    """Soul masses: numShoot carriers (FollowType 1) stay with the caster until one sees somebody with the eyes of
    NpcThinkParam autoSearchNPCThinkID, then their HitBulletID flies at him. `row` gets that child as a plain shot."""
    b = tables["Bullet"].rows[magic["refId"]]
    if (magic["refCategory"] != 1 or b["FollowType"] != 1 or b["autoSearchNPCThinkID"] <= 0 or not 0 < b["numShoot"] <= ORB_LIMIT
            or b["HitBulletID"] <= 0 or any(b[k] for k in ("shootAngle", "shootAngleInterval", "shootAngleXInterval", "shootAngleXZ"))):
        raise ValueError(f"Unreviewed soul mass {sid}")
    _shot(tables, sid, dict(magic, refId=b["HitBulletID"]), row)
    think = tables["NpcThinkParam"].rows[b["autoSearchNPCThinkID"]]
    return dict(spell=sid, count=b["numShoot"], life=b["life"], eye=float(think["eye_dist"]), wide=think["eye_angY"], high=think["eye_angX"])


def _strikes(tables, ident):
    """The attack of a Bullet row when it takes HP, stamina or poise; None otherwise (AtkParam_Pc 5: only an effect)."""
    a = tables["AtkParam_Pc"].rows.get(ident) if ident else None
    if a is None or not any(a[k] for k in ("atkPhys", "atkMag", "atkFire", "atkThun", "atkStam", "atkSuperArmor")):
        return None
    if a["atkAttribute"] != 4:
        raise ValueError(f"unreviewed spell attack {ident}")
    return dict(attack=ident, physical=float(a["atkPhys"]), magic=float(a["atkMag"]), fire=float(a["atkFire"]),
                lightning=float(a["atkThun"]), stamina=float(a["atkStam"]), poise=float(a["atkSuperArmor"]), level=a["dmgLevel"])


def _look(bullets, ident):
    """The FFX of what somebody is touched by: of the sphere a bullet leaves, else of the bullet."""
    b = bullets[ident]
    return next((x["sfxId_Bullet"] for x in (bullets.get(b["HitBulletID"]), b) if x and x["sfxId_Bullet"] > 0), 0)


def _flow(tables, colours, sid, magic, row):
    """A spell of up to three bullets, each launched where the one before it ended: `row` gets the first one's flight, the
    sphere of the second and the first attack; the returned record the rest."""
    bullets = tables["Bullet"].rows
    if magic["refCategory"] != 1:
        raise ValueError(f"unreviewed spell reference {sid}")
    b = bullets[magic["refId"]]
    child = bullets.get(b["HitBulletID"])
    left = bullets.get(child["HitBulletID"]) if child else None
    spread = 0.0
    if left and left["numShoot"] > 1:
        # Chaos Fireball: twelve sparks all round, a spot of lava where each of them ends. Together one disc.
        if left["launchConditionType"] not in ON_EXPIRY or left["atkId_Bullet"] or left["numShoot"] * left["shootAngleInterval"] != 360:
            raise ValueError(f"unreviewed fan {sid}")
        spread = left["initVellocity"] * left["life"]
        while left and left["atkId_Bullet"] == 0:
            left = bullets.get(left["HitBulletID"])
    placed = b["EmittePosType"] == 1
    if (b["accelInRange"] or b["accelOutRange"] or b["launchConditionType"] not in (*ON_EXPIRY, 255) or
            any(b[k] for k in ("shootAngle", "shootAngleInterval", "shootAngleXInterval", "FollowType")) or
            (b["initVellocity"] == 0 and b["EmittePosType"] not in (0, 1)) or (placed and not child) or
            (child and (child["initVellocity"] or child["numShoot"] != 1)) or (left and (left["initVellocity"] or left["hitRadiusMax"] > 0))):
        raise ValueError(f"unreviewed flow {sid}")
    chain = [b, child, left]
    blows = [(i, _strikes(tables, x["atkId_Bullet"])) for i, x in enumerate(chain) if x and _strikes(tables, x["atkId_Bullet"])]
    if len(blows) > 2:
        raise ValueError(f"flow {sid} strikes three times")
    touches = [x["spEffectId0"] for x in chain if x and x["spEffectId0"] > 0]
    lure = child["life"] if touches == [DECOY] else 0.0
    if blows:
        row.update(blows[0][1])
    elif len(touches) != 1 or (touches[0] not in TOUCHES and not lure):
        raise ValueError(f"flow {sid} does nothing")
    after = blows[1][1] if len(blows) > 1 else dict(attack=0, physical=0.0, magic=0.0, fire=0.0, lightning=0.0, stamina=0.0, poise=0.0, level=0)
    handed = bool(child) and shares(b) and shares(child)
    linger_handed = handed and bool(left) and not spread and shares(left)
    near, far, grows = sphere(child or b)
    row.update(bullet=magic["refId"], child=b["HitBulletID"] if child else 0, lifetime=b["life"], initial=b["initVellocity"],
               maximum=b["maxVellocity"], minimum=b["minVellocity"], range=b["dist"], radius=b["hitRadius"], homing=float(b["homingAngle"]),
               homing_begin=b["homingBeginDist"], homing_stop=b["hormingStopRange"], gravity=b["gravityOutRange"], pierce=bool(b["isPenetrate"]))
    if b["gravityInRange"] != b["gravityOutRange"] and b["dist"]:
        raise ValueError(f"flow {sid}: gravity changes on the way")
    if child or b["initVellocity"] == 0:
        row.update(blast=near, blast_max=far, spread=grows, life=(child or b)["life"], expiry=b["launchConditionType"] in ON_EXPIRY)
    return dict(spell=sid, count=b["numShoot"], placed=placed, still=not placed and b["initVellocity"] == 0, aimed=b["lockShootLimitAng"] > 0,
                shared=shares(b), handed=handed, interval=b["shootInterval"], record=b["dmgHitRecordLifeTime"], pitch=b["shootAngleXZ"],
                child_record=(b if handed else child)["dmgHitRecordLifeTime"] if child else 0.0,
                linger=0 if not left else next(k for k, v in bullets.items() if v is left), linger_radius=left["hitRadius"] + spread if left else 0.0,
                linger_life=left["life"] if left else 0.0, linger_handed=linger_handed,
                linger_record=(b if linger_handed else left)["dmgHitRecordLifeTime"] if left else 0.0,
                colour=0 if blows or lure else colours.get(_look(bullets, magic["refId"]), 0),
                after=after, after_from=blows[1][0] if len(blows) > 1 else 0, effect=0 if lure or not touches else touches[0], lure=lure)


def _retort(tables, row):
    """Karmic Justice's answer: a carrier of 0.03 s and a still blast around the caster."""
    m = tables["Magic"].rows[RETORT]
    b = tables["Bullet"].rows[m["refId"]]
    c = tables["Bullet"].rows[b["HitBulletID"]]
    blow = _strikes(tables, c["atkId_Bullet"])
    if b["atkId_Bullet"] or b["initVellocity"] or c["initVellocity"] or c["HitBulletID"] > 0 or not blow:
        raise ValueError("unreviewed retort")
    row.update(blow, bullet=b["HitBulletID"], blast=c["hitRadius"], blast_max=c["hitRadius"], life=c["life"], lifetime=c["life"], radius=0.1)


def _muzzles(game, dummies):
    """For each dummy the point a metre along its forward in the bind pose of c0000, in the port's axes: which way a bullet
    that does not aim leaves."""
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    from .. import coords
    flver = FLVER.from_bytes(next(e for e in Binder.from_path(game / "chr/c0000.chrbnd.dcx").entries if e.name.lower().endswith(".flver")).data)
    out = []
    for ident in sorted(dummies):
        d = next(d for d in flver.dummies if d.reference_id == ident)
        size = math.sqrt(sum(v * v for v in d.forward))
        out.append(dict(dummy=ident, ahead=[float((p + f / size) * m) for p, f, m in zip(d.translate, d.forward, coords.MIRROR)]))
    return out


def extract(game):
    from soulstruct.containers import Binder
    tables, _ = scan_gameparam(game)
    tae = next(e for e in Binder.from_path(game / "chr/c0000.anibnd.dcx").entries
               if e.name.replace("\\", "/").endswith("/a00.tae"))
    taes = parse_tae_ds1(tae.data)
    imports = tae_full_imports_ds1(tae.data)
    named = {CAST_CLIPS[m] + (100 if h and m not in ONE_CLIP else 0) + stage for m in CAST_CLIPS for h in (0, 1)
             for stage in ((0, -WIND, RELEASE) if m == HELD else (0, -WIND))}
    if {c: imports[c] for c in named if c in imports} != CAST_IMPORTS:
        raise ValueError("the cast clips' TAE imports changed")
    clips = []
    for motion in sorted(CAST_CLIPS):
        for hand in (0, 1):
            clip = cast_clip(motion, hand)
            cue, dummy, until = _cue(taes[clip], clip)
            wind = cast_clip(motion, hand, -WIND)
            soonest, latest = _wind(taes[wind], wind)
            clips.append(dict(motion=motion, hand=hand, clip=clip, cue=cue, until=until, dummy=dummy, pack=cast_pack(motion),
                              length=max(e.end for e in taes[clip]), wind=wind, soonest=soonest, latest=latest,
                              release=cast_clip(motion, hand, RELEASE) if motion == HELD else 0))
    failed = [dict(clip=c, length=max(e.end for e in taes[c])) for c in FAILED_CLIPS]
    if any(e.type == 64 for c in FAILED_CLIPS for e in taes[c]):
        raise ValueError("failed cast clip gained a cast cue")
    spells, orbs, flows = [], [], []
    # The colour of a mist or a touch: that of its effect.
    looks = {_look(tables["Bullet"].rows, tables["Magic"].rows[sid]["refId"]) for sid in FLOWS}
    colours = effects(Sources.open(Path(game)), looks - {0})
    skills = {(m["analogDexiterityMin"], m["analogDexiterityMax"]) for m in tables["Magic"].rows.values()}
    if len(skills) != 1:
        raise ValueError("the cast skill differs between spells")
    for sid in (*SPELLS, RETORT):
        m = tables["Magic"].rows[sid]
        if (m["slotLength"] < 1 and sid != RETORT) or m["refType"] not in CAST_CLIPS or m["ezStateBehaviorType"] not in SCHOOLS:
            raise ValueError(f"Unreviewed spell {sid}")
        row = dict(id=sid, uses=max(m["maxQuantity"], 0), slots=m["slotLength"], intelligence=m["requirementIntellect"],
                   faith=m["requirementFaith"], school=m["ezStateBehaviorType"], motion=m["refType"], kind=KINDS.get(sid, 1),
                   bullet=0, child=0, attack=0, physical=0.0, magic=0.0, fire=0.0, lightning=0.0, stamina=0.0, poise=0.0,
                   level=0, initial=0.0, maximum=0.0, minimum=0.0, accel_time=0.0, acceleration=0.0,
                   lifetime=0.0, range=0.0, radius=0.0, homing=0.0, homing_begin=0.0, homing_stop=0.0, gravity=0.0,
                   blast=0.0, blast_max=0.0, spread=0.0, life=0.0, pierce=False, expiry=False, effect=0,
                   pellets=1, fan=0.0, far_gravity=-1.0)
        if sid == RETORT:
            _retort(tables, row)
        elif KINDS[sid] in (0, 1):
            _shot(tables, sid, m, row)
        elif KINDS[sid] == 5:
            flows.append(_flow(tables, colours, sid, m, row))
        elif KINDS[sid] == 4:
            orbs.append(_orbs(tables, sid, m, row))
        elif m["refCategory"] == 2:
            row["effect"] = m["refId"]
        if sid == RETORT:
            retort = row
        else:
            spells.append(row)
    catalysts = []
    for wid in CATALYSTS:
        w = tables["EquipParamWeapon"].rows[wid]
        if w["wepmotionCategory"] != 41 or w["weaponCategory"] != 8:
            raise ValueError(f"Unreviewed catalyst {wid}")
        # Field names are shuffled in this PARAMDEF: enableMagic = sorcery, enableMiracle = miracles,
        # enableSorcery = pyromancy (the Pyromancy Flame).
        schools = (1 if w["enableMagic"] else 0) | (2 if w["enableMiracle"] else 0) | (4 if w["enableSorcery"] else 0)
        catalysts.append(dict(id=wid, schools=schools, correct_magic=w["correctMagic"], correct_faith=w["correctFaith"],
                              graph=w["correctType"], strength=w["properStrength"], intelligence=w["properMagic"],
                              faith=w["properFaith"]))
    graphs = []
    for g in GRAPHS:
        r = tables["CalcCorrectGraph"].rows[g]
        graphs.append(dict(id=g, stage=[r[f"stageMaxVal{i}"] for i in range(5)],
                           grow=[r[f"stageMaxGrowVal{i}"] for i in range(5)],
                           power=[r[f"adjPt_maxGrowVal{i}"] for i in range(5)]))
    starts = []
    for cls in (3006, 3007, 3008):
        r = tables["CharaInitParam"].rows[cls]
        starts.append(dict(cls=cls, spell=r["equip_Spell_01"], catalyst=r["equip_Subwep_Right"]))
    muzzles = _muzzles(game, {c["dummy"] for c in clips})
    return dict(clips=clips, failed=failed, spells=spells, orbs=orbs, flows=flows, retort=retort, skill=skills.pop(), muzzles=muzzles,
                catalysts=catalysts, graphs=graphs, starts=starts)


def _f(v):
    t = f"{float(v):.9g}"
    return (t if any(ch in t for ch in ".en") else t + ".0") + "f"


def header(data):
    from ..weapon_packs import CATALYST_GROUP, pack_part_bits
    out = ["// Generated from local DSR by dsconv.gameplay.player_magic.", "#pragma once", "#include <cstdint>",
           "namespace ds::gameplay::magic_source {",
           "enum School : uint8_t { kSorcery=0, kMiracle=1, kPyromancy=2 };",
           "// Magic.refType -> c0000 cast clip; hand 0 = catalyst in the left hand (64xx), 1 = right (65xx).",
           "// cue: TAE64 CastHighlightedMagic start (s); until: its end when the cast goes on for that long, else 0; dummy: its",
           "// DummyPoly; length: last TAE event end (s). pack: the clip pack wp_a<pack> that holds the clips.",
           "// wind: the clip before it, which a cast skill of 1 ends at `soonest`, one of 0 at `latest` (0, 0: only its own end).",
           "// release: a cast that goes round while the button is held ends with this clip.",
           "struct CastClip { uint8_t motion,hand,pack; uint32_t clip; float cue,until; int32_t dummy; float length; uint32_t wind; float soonest,latest; uint32_t release; };",
           "inline constexpr CastClip kCastClips[]={"]
    out += [f"    {{{c['motion']},{c['hand']},{c['pack']},{c['clip']},{_f(c['cue'])},{_f(c['until'])},{c['dummy']},{_f(c['length'])},"
            f"{c['wind']},{_f(c['soonest'])},{_f(c['latest'])},{c['release']}}}," for c in data["clips"]]
    out += ["};", "// Failed cast (ESD state 132), by hand.",
            f"constexpr uint32_t kFailedClips[2]={{{data['failed'][0]['clip']},{data['failed'][1]['clip']}}};",
            f"constexpr float kFailedLength[2]={{{_f(data['failed'][0]['length'])},{_f(data['failed'][1]['length'])}}};",
            "// The cast skill is 0 up to the first dexterity and 1 from the second on (Magic.analogDexiterityMin, Max).",
            f"constexpr uint8_t kSkillFrom={data['skill'][0]},kSkillTo={data['skill'][1]};",
            "// The point a metre along the forward of a cast dummy, in the bind pose of c0000 (the bullets that do not aim).",
            "struct Muzzle { int32_t dummy; float ahead[3]; };", "inline constexpr Muzzle kMuzzles[]={",
            *(f"    {{{m['dummy']},{{{','.join(map(_f, m['ahead']))}}}}}," for m in data["muzzles"]), "};",
            "enum Kind : uint8_t { kShot=0, kBurst=1, kSelf=2, kWeaponBuff=3, kOrbs=4, kFlow=5, kReturn=6 };",
            "// Magic row. kShot/kBurst: its Bullet, the HitBulletID child that blasts and the AtkParam_Pc of the one that hurts;",
            "// pierce: isPenetrate; expiry: the child also starts at the end of the bullet's life. kSelf: effect_source;",
            "// kWeaponBuff: coating_source. kOrbs: the shot of one soul mass; the rest is in kOrbTable. kFlow: kFlows. homing: degrees per second toward the locked target, after homing_begin metres",
            "// and until homing_stop metres from it.",
            "struct Spell {",
            "    uint32_t id; uint16_t uses; uint8_t slots,intelligence,faith,school,motion,kind;",
            "    uint32_t bullet,child,attack; float physical,magic,fire,lightning,stamina,poise; uint8_t level;",
            "    float initial,maximum,minimum,accel_time,acceleration,lifetime,range,radius,homing,homing_begin,homing_stop,gravity;",
            "    float blast,blast_max,spread,life; bool pierce,expiry; uint32_t effect;",
            "    // pellets, fan, far_gravity (rows without them: one pellet, no fan, gravity all the way): a shot of `pellets` bullets, `fan` degrees",
            "    // apart, centred on the aim; far_gravity (>= 0) is the gravity beyond `range`, gravity the one before it.",
            "    uint8_t pellets=1; float fan=0,far_gravity=-1;",
            "};", "inline constexpr Spell kSpells[]={"]
    strikes = ("physical", "magic", "fire", "lightning", "stamina", "poise")

    def spell(s):
        return "{" + ",".join(
            [str(s[k]) for k in ("id", "uses", "slots", "intelligence", "faith", "school", "motion", "kind", "bullet", "child",
                                 "attack")] +
            [_f(s[k]) for k in strikes] + [str(s["level"])] +
            [_f(s[k]) for k in ("initial", "maximum", "minimum", "accel_time", "acceleration", "lifetime", "range", "radius",
                                "homing", "homing_begin", "homing_stop", "gravity", "blast", "blast_max", "spread", "life")] +
            ["true" if s["pierce"] else "false", "true" if s["expiry"] else "false", str(s["effect"])] +
            ([str(s["pellets"]), _f(s["fan"]), _f(s["far_gravity"])] if s["pellets"] > 1 else [])) + "}"
    out += [f"    {spell(s)}," for s in data["spells"]]
    out += ["};", "// What Karmic Justice answers with; nobody can attune it.", f"inline constexpr Spell kRetort={spell(data['retort'])};",
            "// The rest of a kFlow: count bullets leave every `interval` seconds while the cast goes on. placed: anywhere on the",
            "// ground around the caster; still: the first bullet does not fly; aimed: it turns to the locked target, else it leaves",
            "// where its dummy points, pitch degrees up. record: seconds until it hits the same target again, child_record: of the",
            "// blast. shared: all of the cast have one hit list, handed: their blasts too, linger_handed: and what",
            "// those leave behind (linger).",
            "// after_*: the blow from phase after_from on (1 the blast, 2 what it leaves), 0: the same all the time.",
            "// effect: the SpEffect of whoever it touches, colour: of its FFX, 0xRRGGBB. lure: seconds enemies go to where the first bullet ended.",
            "struct Flow {", "    uint32_t spell; uint8_t count; bool placed,still,aimed,shared,handed; float interval,record,pitch,child_record;",
            "    uint32_t linger; float linger_radius,linger_life,linger_record;",
            "    uint8_t after_from; uint32_t after_attack; float after_physical,after_magic,after_fire,after_lightning,after_stamina,after_poise; uint8_t after_level;",
            "    uint32_t effect; float lure; bool linger_handed; uint32_t colour;", "};", "inline constexpr Flow kFlows[]={"]
    for f in data["flows"]:
        a = f["after"]
        out.append("    {" + ",".join(
            [str(f["spell"]), str(f["count"]), *(str(f[k]).lower() for k in ("placed", "still", "aimed", "shared", "handed")),
             *(_f(f[k]) for k in ("interval", "record", "pitch", "child_record")), str(f["linger"]),
             *(_f(f[k]) for k in ("linger_radius", "linger_life", "linger_record")), str(f["after_from"]), str(a["attack"]),
             *(_f(a[k]) for k in strikes), str(a["level"]), str(f["effect"]), _f(f["lure"]),
             str(f["linger_handed"]).lower(), f"0x{f['colour']:06X}"]) + "},")
    out += ["};",
            "// Soul masses of a cast: how many at most, how long they wait (s), and the eyes they look with (metres, degrees of",
            "// the whole cone, from the caster's facing). They stand on an arc of kOrbArc radians, radius and height in shares of",
            "// the caster's height kOrbCaster, and look around after kOrbDelay seconds. kOrbMinds: intelligence of the 2nd to 5th.",
            f"constexpr uint8_t kMaxOrbs={ORB_LIMIT};",
            f"constexpr float kOrbArc={_f(ORB_ARC)},kOrbRadius={_f(ORB_RADIUS)},kOrbHeight={_f(ORB_HEIGHT)},kOrbDelay={_f(ORB_DELAY)},kOrbCaster={_f(ORB_CASTER)};",
            f"constexpr uint8_t kOrbMinds[]={{{','.join(map(str, ORB_MINDS))}}};",
            "struct Orbs { uint32_t spell; uint8_t count; float life,eye; uint8_t wide,high; };", "inline constexpr Orbs kOrbTable[]={"]
    out += [f"    {{{o['spell']},{o['count']},{_f(o['life'])},{_f(o['eye'])},{o['wide']},{o['high']}}}," for o in data["orbs"]]
    out += ["};",
            "// EquipParamWeapon catalysts; schools bit 1<<School (enableMagic/enableMiracle/enableSorcery).",
            "// pack_bit: the catalyst's mesh in the catalyst pack wp_a41 (on R_Weapon), kNoMeshBit when its",
            "// source part has no mesh (the Pyromancy Flame).",
            f"constexpr uint8_t kCatalystPackGroup = {CATALYST_GROUP}, kNoMeshBit = 255;",
            "struct Catalyst { uint32_t id; uint8_t schools; float correct_magic,correct_faith; uint8_t graph,strength,intelligence,faith,pack_bit; };",
            "inline constexpr Catalyst kCatalysts[]={"]
    bits = pack_part_bits(CATALYST_GROUP)
    out += [f"    {{{c['id']},{c['schools']},{_f(c['correct_magic'])},{_f(c['correct_faith'])},{c['graph']},"
            f"{c['strength']},{c['intelligence']},{c['faith']},{bits.get(c['id'], 255)}}}," for c in data["catalysts"]]
    out += ["};", "struct Graph { uint8_t id; float stage[5],grow[5],power[5]; };", "constexpr Graph kGraphs[]={"]
    for g in data["graphs"]:
        out.append(f"    {{{g['id']},{{{','.join(_f(v) for v in g['stage'])}}},{{{','.join(_f(v) for v in g['grow'])}}},"
                   f"{{{','.join(_f(v) for v in g['power'])}}}}},")
    out += ["};", "// CharaInitParam caster classes: equip_Spell_01 and the catalyst (equip_Subwep_Right).",
            "struct Start { uint32_t cls,spell,catalyst; };", "constexpr Start kStarts[]={"]
    out += [f"    {{{s['cls']},{s['spell']},{s['catalyst']}}}," for s in data["starts"]]
    out += ["};",
            "inline const Spell* spell(uint32_t id) { for(const auto& s:kSpells)if(s.id==id)return &s;return nullptr; }",
            "inline const Flow* flow(uint32_t id) { for(const auto& f:kFlows)if(f.spell==id)return &f;return nullptr; }",
            "inline const Orbs* orbs(uint32_t id) { for(const auto& o:kOrbTable)if(o.spell==id)return &o;return nullptr; }",
            "inline const Catalyst* catalyst(uint32_t id) { for(const auto& c:kCatalysts)if(c.id==id)return &c;return nullptr; }",
            "inline const Graph* graph(uint32_t id) { for(const auto& g:kGraphs)if(g.id==id)return &g;return nullptr; }",
            "inline const CastClip* castClip(uint8_t motion,uint8_t hand) {",
            "    for(const auto& c:kCastClips){if(c.motion==motion && c.hand==hand)return &c;}",
            "    return nullptr;",
            "}",
            "} // namespace ds::gameplay::magic_source", ""]
    return "\n".join(out)
